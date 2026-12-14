// CNet: see net.h. Worker/socket/entropy code adapted from retrotls/symbian/src/retrotls.cpp
// (RetroTLS 0.4.0, MIT). One worker thread owns RSocketServ/RConnection/rtls_ctx.
#include <e32base.h>
#include <e32std.h>
#include <e32math.h>
#include <es_sock.h>
#include <in_sock.h>
#include <commdbconnpref.h>
#include <commdb.h>
#include <es_enum.h>
#include <f32file.h>
#include <hal.h>
#include <random.h>

#include "rtls.h"
#include "net.h"
#include "log.h"
#include "ui_log.h"

enum { ST_FREE = 0, ST_QUEUED, ST_RUNNING, ST_DELIVER, ST_RELEASE };

const TInt KMaxJobs = 64;
const TInt KPollUs = 100000;
const TInt KDnsSecs = 40;
const TInt KConnectSecs = 40;
const TInt KIoSecs = 60;
const TInt KStartSecs = 20;        // RConnection::Start cap (worker thread), first access point
const TInt KStartNextSecs = 12;    // the same for each fallback access point
const TInt KMaxStartTries = 5;     // access points tried per attempt
const TInt KOfflineBackoffSecs = 20; // after every access point failed, fail fast for this long
const TInt KWorkerStack = 0x10000;
const TInt KWorkerHeapMin = 0x20000;
// Files are opened EFileShareAny so the video stream can read a file while its next piece
// is appended (vfetch's windows).
const TInt KWorkerHeapMax = 0x1400000;  // 20 MB: an 8 MB body can double while it grows
const TInt KFileBuf = 16384;
const TInt KMaxHeaders = 32768;
const TInt KMaxPostBody = 0x40000;
const TInt KMaxRetries = 3;

struct TJob {
    volatile TInt iState;
    volatile TInt iCancel;
    volatile TInt iDone;
    volatile TInt iTotal;
    TInt iId, iPrio, iIap, iRetries;
    TBool iAppend;
    TInt iRangeFrom;
    char* iUrl;            // UI heap, freed by the UI thread after delivery
    char* iHeaders;
    TUint8* iPost;
    TInt iPostLen;
    TFileName* iPath;      // NULL = memory mode
    // result
    TInt iErr, iHttp, iMs;
    TBool iReused;
    TUint8* iBody;         // WORKER heap, freed by the worker
    TInt iBodyLen, iBodyCap;
};

struct TNetImpl {
    TJob iJobs[KMaxJobs];
    TInt iNextId;
    RCriticalSection iLock;
    RSemaphore iSem;
    RThread iThread;
    RThread iUi;
    TBool iThreadUp;
    volatile TInt iQuit;
    volatile TInt iDropReq;   // UI asked the worker to close the idle connection
    volatile TInt iSignalled;
    volatile TInt iIap;
    volatile TInt iMaxBody;
    volatile TInt iOffline;        // 1 = the last connection start failed
    volatile TInt iRetryNow;       // UI asks: skip the back-off once
    TInt iLastMs;
    TBool iLastReused;
    CNet* iOwner;
};

static const char* StrStr(const char* aHay, const char* aNeedle)
{
    for (; *aHay; aHay++) {
        const char *a = aHay, *b = aNeedle;
        while (*a && *b && *a == *b) { a++; b++; }
        if (!*b) return aHay;
    }
    return NULL;
}

static void CopyN(char* aDst, const TDesC8& aSrc)
{
    Mem::Copy(aDst, aSrc.Ptr(), aSrc.Length());
    aDst[aSrc.Length()] = 0;
}

// ------------------------------------------------------------------ worker

enum { W_RESOLVER, W_SOCKET, W_CONN };

struct TIapList;

class CWorker
{
public:
    TNetImpl* iM;
    RFs iFs;
    RSocketServ iSs;
    RConnection iConn;
    TBool iConnOpen;
    TBool iConnUp;
    TInt iConnIap;
    TBool iFreshConn;
    RHostResolver iRes;
    RSocket iSock;
    TBool iSockOpen;
    RTimer iTimer;
    TJob* iJob;
    TBool iPreempted;
    TBool iSawReuse;
    rtls_ctx* iCtx;
    RFile iFile;
    TBool iFileOpen;
    TUint8* iFbuf;
    TInt iFlen;
    TInt iAppendBase;
    TUint32 iTimings[16];
    TInt iTimingN;
    TUint32 iFailTick;      // User::NTickCount() of the last failed start (0 = none)
    TInt iFailErr;
    TInt iThumbN, iThumbErr, iThumbMs;   // thumbnail jobs: logged 1 line per 20
    rtls_io iIo;

    TInt Wait(TRequestStatus& aStat, TInt aSecs, TInt aWhich);
    void CancelOp(TInt aWhich);
    TInt StartNet();
    TInt OpenConn();
    TInt ReadIntFile(const TDesC& aPath);
    void ListIaps(TInt aRequested, TIapList& aOut);
    void StopNet();
    void Entropy(unsigned char* aBuf, size_t aLen);
    void RunJob(TJob* aJob);
    void SetupIo();
    void DropConn();
    TInt Flush();
    TBool ShouldAbort();
    void AddTiming() { iTimings[iTimingN++ & 15] = User::FastCounter(); }
};

// Abort the running job: user cancel, shutdown, or a more urgent job waiting
// while this one is prefetch/thumbnail class (it is requeued).
TBool CWorker::ShouldAbort()
{
    if (iM->iQuit || (iJob && iJob->iCancel)) return ETrue;
    if (iJob && iJob->iPrio >= KNetPrioPrefetch && iJob->iRetries < KMaxRetries) {
        TBool urgent = EFalse;
        iM->iLock.Wait();
        for (TInt i = 0; i < KMaxJobs; i++) {
            TJob& j = iM->iJobs[i];
            if (j.iState == ST_QUEUED && j.iPrio < KNetPrioPrefetch) { urgent = ETrue; break; }
        }
        iM->iLock.Signal();
        if (urgent) { iPreempted = ETrue; return ETrue; }
    }
    return EFalse;
}

TInt CWorker::Wait(TRequestStatus& aStat, TInt aSecs, TInt aWhich)
{
    TInt ticks = 0;
    for (;;) {
        TRequestStatus ts;
        iTimer.After(ts, KPollUs);
        User::WaitForRequest(aStat, ts);
        if (aStat != KRequestPending) {
            iTimer.Cancel();
            User::WaitForRequest(ts);
            AddTiming();
            return aStat.Int();
        }
        ticks++;
        TBool timeout = aSecs > 0 && ticks >= aSecs * (1000000 / KPollUs);
        if (timeout || ShouldAbort()) {
            CancelOp(aWhich);
            User::WaitForRequest(aStat);
            return timeout ? KErrTimedOut : KErrCancel;
        }
    }
}

void CWorker::CancelOp(TInt aWhich)
{
    switch (aWhich) {
    case W_RESOLVER: iRes.Cancel(); break;
    case W_SOCKET: iSock.CancelAll(); break;
    case W_CONN: iConn.Close(); iConnOpen = EFalse; iConnUp = EFalse; break;
    }
}

void CWorker::StopNet()
{
    if (iSockOpen) { iSock.Close(); iSockOpen = EFalse; }
    if (iConnOpen) { iConn.Close(); iConnOpen = EFalse; }
    iConnUp = EFalse;
}

_LIT(KIapOverride, "E:\\retrotube_iap.txt");
_LIT(KIapLast, "E:\\Data\\RetroTube\\iap.txt");

TInt CWorker::ReadIntFile(const TDesC& aPath)
{
    RFile f;
    if (f.Open(iFs, aPath, EFileRead | EFileShareAny) != KErrNone) return 0;
    TBuf8<24> b;
    f.Read(b);
    f.Close();
    TLex8 lex(b);
    TInt v = 0;
    if (lex.Val(v) != KErrNone) return 0;
    return v;
}

// Access point candidates, tried in order until one starts (prompt-free). Several are tried
// because the first guess can be wrong: a saved IAP for a network that is out of range, a
// mobile-data IAP without a data plan, or the "Easy WLAN" search entry, which never starts
// without a prompt.
struct TIapList
{
    enum { KMax = 8 };
    TInt iId[KMax];
    const char* iHow[KMax];
    TInt iN;
    void Add(TInt aId, const char* aHow)
    {
        if (aId <= 0 || iN >= KMax) return;
        for (TInt i = 0; i < iN; i++) if (iId[i] == aId) return;
        iId[iN] = aId; iHow[iN] = aHow; iN++;
    }
};

struct TIapScan { TInt iLast, iLastOk; TInt iWlan[TIapList::KMax], iWlanN; TInt iOther[TIapList::KMax], iOtherN; };

static TBool IsSearchEntry(const TDesC& aLowerName)
{
    return aLowerName.Find(_L("easy")) >= 0 || aLowerName.Find(_L("search")) >= 0;
}

static void ScanIapsL(CCommsDatabase* aDb, TIapScan& aOut)
{
    CCommsDbTableView* t = aDb->OpenTableLC(TPtrC(IAP));
    for (TInt r = t->GotoFirstRecord(); r == KErrNone; r = t->GotoNextRecord()) {
        TUint32 id = 0;
        t->ReadUintL(TPtrC(COMMDB_ID), id);
        TBuf<64> name, bearer;
        TRAPD(e1, t->ReadTextL(TPtrC(COMMDB_NAME), name));
        TRAPD(e2, t->ReadTextL(TPtrC(IAP_BEARER_TYPE), bearer));
        if (e1 != KErrNone) name.Zero();
        if (e2 != KErrNone) bearer.Zero();
        name.LowerCase();
        if (name.Find(_L("mms")) >= 0 || name.Find(_L("wap")) >= 0) continue;
        TBool wlan = bearer.Find(_L("LAN")) >= 0 || name.Find(_L("wlan")) >= 0;
        if (wlan && IsSearchEntry(name)) continue;          // Easy WLAN: always prompts
        if ((TInt)id == aOut.iLast) aOut.iLastOk = (TInt)id;
        if (wlan) { if (aOut.iWlanN < TIapList::KMax) aOut.iWlan[aOut.iWlanN++] = (TInt)id; }
        else if (aOut.iOtherN < TIapList::KMax) aOut.iOther[aOut.iOtherN++] = (TInt)id;
    }
    CleanupStack::PopAndDestroy(t);
}

// Order: override file, the user's choice, the phone's active connection, the last IAP that
// worked, every saved Wi-Fi network, then the rest (mobile data). MMS/WAP entries are skipped.
void CWorker::ListIaps(TInt aRequested, TIapList& aOut)
{
    aOut.iN = 0;
    aOut.Add(ReadIntFile(KIapOverride), "override file");
    aOut.Add(aRequested, "chosen in settings");
    TUint count = 0;
    if (iConn.Open(iSs) == KErrNone) {
        if (iConn.EnumerateConnections(count) == KErrNone) {
            for (TUint i = 1; i <= count; i++) {
                TPckgBuf<TConnectionInfo> info;
                if (iConn.GetConnectionInfo(i, info) == KErrNone && info().iIapId > 0)
                    aOut.Add((TInt)info().iIapId, "active connection");
            }
        }
        iConn.Close();
    }
    TIapScan sc;
    sc.iLast = ReadIntFile(KIapLast); sc.iLastOk = 0; sc.iWlanN = 0; sc.iOtherN = 0;
    CCommsDatabase* db = NULL;
    TRAPD(err, db = CCommsDatabase::NewL(EDatabaseTypeIAP));
    if (err == KErrNone) {
        TRAPD(err2, ScanIapsL(db, sc));
        if (err2 != KErrNone) LogF("net: access point list read failed %d", err2);
    } else {
        LogF("net: CommDB open failed %d", err);
    }
    delete db;
    aOut.Add(sc.iLastOk, "last used");
    for (TInt i = 0; i < sc.iWlanN; i++) aOut.Add(sc.iWlan[i], "saved Wi-Fi");
    for (TInt i = 0; i < sc.iOtherN; i++) aOut.Add(sc.iOther[i], "other");
}

// RConnection::Open can fail with -4 (no memory) when the socket server session went bad or
// the phone is short of RAM. Reconnect the session and try again before giving up.
TInt CWorker::OpenConn()
{
    TInt err = iConn.Open(iSs);
    for (TInt i = 0; err != KErrNone && i < 2; i++) {
        LogF("net: RConnection::Open failed %d, reconnecting the socket server (try %d)", err, i + 1);
        iSs.Close();
        User::After(i == 0 ? 200000 : 1000000);
        TInt e2 = iSs.Connect();
        if (e2 != KErrNone) { LogF("net: RSocketServ::Connect failed %d", e2); err = e2; continue; }
        err = iConn.Open(iSs);
    }
    return err;
}

TInt CWorker::StartNet()
{
    iFreshConn = EFalse;
    if (iConnUp && iConnIap == iJob->iIap) return KErrNone;
    StopNet();
    // offline: fail fast instead of starting (and maybe waiting on) a connection for every request
    if (iFailTick && !iM->iRetryNow) {
        TInt tickMs = 1;
        HAL::Get(HALData::ENanoTickPeriod, tickMs);     // microseconds per nano tick
        TUint32 ago = User::NTickCount() - iFailTick;
        if ((TInt64)ago * (tickMs > 0 ? tickMs : 1000) < (TInt64)KOfflineBackoffSecs * 1000000)
            return iFailErr ? iFailErr : KErrNotReady;
    }
    iM->iRetryNow = 0;
    TIapList list;
    ListIaps(iJob->iIap, list);
    if (list.iN == 0) {
        // never RConnection::Start() without an IAP: that may show the access point prompt
        LogF("net: offline (no access point found), retry in %d s", KOfflineBackoffSecs);
        iFailTick = User::NTickCount();
        iFailErr = KErrNotFound;
        iM->iOffline = 1;
        return KErrNotFound;
    }
    TInt err = KErrNotFound;
    TInt iap = 0;
    const TInt tries = list.iN < KMaxStartTries ? list.iN : KMaxStartTries;
    for (TInt k = 0; k < tries; k++) {
        iap = list.iId[k];
        err = OpenConn();
        if (err != KErrNone) {
            TInt freeRam = 0;
            HAL::Get(HALData::EMemoryRAMFree, freeRam);
            LogF("net: offline (cannot open a connection: %d, phone RAM free %d KB), retry in %d s",
                err, freeRam / 1024, KOfflineBackoffSecs);
            iFailTick = User::NTickCount();
            iFailErr = err;
            iM->iOffline = 1;
            return err;
        }
        iConnOpen = ETrue;
        TRequestStatus st;
        TCommDbConnPref pref;
        LogF("net: starting connection, IAP %d (%s, %d of %d)", iap, list.iHow[k], k + 1, tries);
        pref.SetIapId(iap);
        pref.SetDialogPreference(ECommDbDialogPrefDoNotPrompt);
        iConn.Start(pref, st);
        err = Wait(st, k == 0 ? KStartSecs : KStartNextSecs, W_CONN);
        if (err == KErrNone) break;
        StopNet();
        if (err == KErrCancel) return err;     // preempted / cancelled: not an offline sign
        LogF("net: IAP %d did not start (%d)", iap, err);
    }
    if (err != KErrNone) {
        LogF("net: offline (no access point started, last error %d), retry in %d s", err, KOfflineBackoffSecs);
        iFailTick = User::NTickCount();
        iFailErr = err;
        iM->iOffline = 1;
        return err;
    }
    iFailTick = 0;
    iM->iOffline = 0;
    iConnUp = ETrue;
    iConnIap = iJob->iIap;
    iFreshConn = ETrue;
    LogF("net: connection up, IAP %d", iap);
    if (iap > 0) {
        iFs.MkDirAll(KIapLast);
        RFile f;
        if (f.Replace(iFs, KIapLast, EFileWrite) == KErrNone) {
            TBuf8<16> b;
            b.AppendNum(iap);
            f.Write(b);
            f.Close();
        }
    }
    return KErrNone;
}

void CWorker::Entropy(unsigned char* aBuf, size_t aLen)
{
    struct {
        TUint32 r[8];
        TUint32 fast, tick, ntick;
        TInt64 home, utc;
        TInt hal[6];
        TUint32 tid, pid, sp, heap, heapsz;
        TUint32 jitter[16];
        TUint32 timings[16];
    } e;
    Mem::FillZ(&e, sizeof e);
    for (TInt i = 0; i < 8; i++) e.r[i] = Math::Random();
    e.fast = User::FastCounter();
    e.tick = User::TickCount();
    e.ntick = User::NTickCount();
    TTime t;
    t.HomeTime(); e.home = t.Int64();
    t.UniversalTime(); e.utc = t.Int64();
    HAL::Get(HALData::EMemoryRAMFree, e.hal[0]);
    HAL::Get(HALData::EMachineUid, e.hal[1]);
    HAL::Get(HALData::ESystemTickPeriod, e.hal[2]);
    HAL::Get(HALData::ECPUSpeed, e.hal[3]);
    HAL::Get(HALData::EPowerBatteryStatus, e.hal[4]);
    HAL::Get(HALData::EDisplayState, e.hal[5]);
    e.tid = (TUint32)RThread().Id();
    e.pid = (TUint32)RProcess().Id();
    e.sp = (TUint32)&e;
    e.heap = (TUint32)iCtx;
    TInt biggest = 0;
    e.heapsz = (TUint32)User::Available(biggest) ^ ((TUint32)biggest << 7);
    for (TInt j = 0; j < 16; j++) {
        TUint32 a = User::FastCounter();
        if (j & 3) User::AfterHighRes(1); else User::After(0);
        e.jitter[j] = User::FastCounter() - a;
    }
    Mem::Copy(e.timings, iTimings, sizeof iTimings);
    rtls_entropy_add(iCtx, &e, sizeof e);

    TPtr8 out(aBuf, 0, (TInt)aLen);
    out.SetLength((TInt)aLen);
    out.FillZ();
    RRandomSession rs;
    TRAPD(err, rs.ConnectL());
    if (err == KErrNone) { err = rs.GetRandom(out); rs.Close(); }
    if (err != KErrNone) {
        for (TInt k = 0; k < (TInt)aLen; k++)
            aBuf[k] = (unsigned char)(Math::Random() ^ User::FastCounter());
    }
}

// ---------------------------------------------------------- core callbacks

static CWorker* W(void* aCtx) { return (CWorker*)aCtx; }

static int cb_connect(void* ctx, const char* host, int port, int* oserr)
{
    CWorker* w = W(ctx);
    const TInt KMaxAddrs = 8;
    const TInt KPerAddrSecs = 8;
    for (TInt attempt = 0; attempt < 2; attempt++) {
        TInt err = w->StartNet();
        if (err == KErrCancel) return RTLS_E_CANCEL;
        if (err != KErrNone) { *oserr = err; return RTLS_E_NET; }

        TInetAddr addrs[KMaxAddrs];
        TInt n = 0;
        TBuf<RTLS_HOST_MAX> h;
        h.Copy(TPtrC8((const TUint8*)host).Left(RTLS_HOST_MAX - 1));
        if (addrs[0].Input(h) == KErrNone) {
            n = 1;
        } else {
            err = w->iRes.Open(w->iSs, KAfInet, KProtocolInetUdp, w->iConn);
            if (err == KErrNone) {
                TNameEntry ne;
                TRequestStatus st;
                w->iRes.GetByName(h, ne, st);
                err = w->Wait(st, KDnsSecs, W_RESOLVER);
                while (err == KErrNone && n < KMaxAddrs) {
                    TInetAddr a(ne().iAddr);
                    if (a.Family() == KAfInet) addrs[n++] = a;
                    w->iRes.Next(ne, st);
                    if (w->Wait(st, 5, W_RESOLVER) != KErrNone) break;
                }
                if (n > 0) err = KErrNone;
                w->iRes.Close();
            }
            if (err == KErrCancel) return RTLS_E_CANCEL;
            if (err == KErrNone && n == 0) err = KErrNotFound;
            if (err != KErrNone) {
                LogF("net: DNS lookup failed %d", err);
                if (!w->iFreshConn && attempt == 0 && err != KErrTimedOut) { w->StopNet(); continue; }
                *oserr = err;
                return err == KErrTimedOut ? RTLS_E_TIMEOUT : RTLS_E_DNS;
            }
        }
        TInt lastErr = KErrNone;
        for (TInt i = 0; i < n; i++) {
            TInetAddr addr = addrs[i];
            addr.SetPort(port);
            err = w->iSock.Open(w->iSs, KAfInet, KSockStream, KProtocolInetTcp, w->iConn);
            if (err != KErrNone) { lastErr = err; break; }
            w->iSockOpen = ETrue;
            TRequestStatus st;
            w->iSock.Connect(addr, st);
            err = w->Wait(st, n > 1 ? KPerAddrSecs : KConnectSecs, W_SOCKET);
            if (err == KErrNone) return 0;
            w->iSock.Close();
            w->iSockOpen = EFalse;
            if (err == KErrCancel) return RTLS_E_CANCEL;
            lastErr = err;
        }
        if (!w->iFreshConn && attempt == 0 && lastErr != KErrTimedOut) { w->StopNet(); continue; }
        *oserr = lastErr;
        return lastErr == KErrTimedOut ? RTLS_E_TIMEOUT : RTLS_E_CONNECT;
    }
    return RTLS_E_CONNECT;
}

static int cb_send(void* ctx, const unsigned char* buf, size_t len, int* oserr)
{
    CWorker* w = W(ctx);
    TPtrC8 p(buf, (TInt)len);
    TRequestStatus st;
    w->iSock.Write(p, st);
    TInt err = w->Wait(st, KIoSecs, W_SOCKET);
    if (err == KErrNone) return (int)len;
    *oserr = err;
    if (err == KErrCancel) return RTLS_IO_CANCEL;
    if (err == KErrTimedOut) return RTLS_IO_TIMEOUT;
    return RTLS_IO_ERR;
}

static int cb_recv(void* ctx, unsigned char* buf, size_t len, int* oserr)
{
    CWorker* w = W(ctx);
    TPtr8 p(buf, 0, (TInt)len);
    TSockXfrLength xl;
    TRequestStatus st;
    w->iSock.RecvOneOrMore(p, 0, st, xl);
    TInt err = w->Wait(st, KIoSecs, W_SOCKET);
    if (err == KErrNone) return p.Length() > 0 ? p.Length() : RTLS_IO_EOF;
    if (err == KErrEof) return RTLS_IO_EOF;
    *oserr = err;
    if (err == KErrCancel) return RTLS_IO_CANCEL;
    if (err == KErrTimedOut) return RTLS_IO_TIMEOUT;
    return RTLS_IO_ERR;
}

static void cb_close(void* ctx)
{
    CWorker* w = W(ctx);
    if (w->iSockOpen) { w->iSock.Close(); w->iSockOpen = EFalse; }
}

static void cb_entropy(void* ctx, unsigned char* buf, size_t len) { W(ctx)->Entropy(buf, len); }

TInt CWorker::Flush()
{
    if (iFlen > 0 && iFileOpen) {
        TInt err = iFile.Write(TPtrC8(iFbuf, iFlen));
        iFlen = 0;
        return err;
    }
    iFlen = 0;
    return KErrNone;
}

static int cb_sink(void* ctx, const unsigned char* data, size_t len)
{
    CWorker* w = W(ctx);
    TJob* j = w->iJob;
    if (!j->iPath) {   // memory mode
        if (len == 0) return 0;
        TInt need = j->iBodyLen + (TInt)len;
        if (need > w->iM->iMaxBody) return KErrOverflow;
        if (need > j->iBodyCap) {
            TInt cap = j->iBodyCap ? j->iBodyCap * 2 : 16384;
            while (cap < need) cap *= 2;
            if (j->iTotal > need && j->iTotal <= w->iM->iMaxBody && j->iBodyCap == 0)
                cap = j->iTotal;   // Content-Length known: one allocation
            TUint8* nb = (TUint8*)User::ReAlloc(j->iBody, cap);
            if (!nb) return KErrNoMemory;
            j->iBody = nb;
            j->iBodyCap = cap;
        }
        Mem::Copy(j->iBody + j->iBodyLen, data, len);
        j->iBodyLen += (TInt)len;
        return 0;
    }
    if (!w->iFileOpen) {
        w->iFs.MkDirAll(*j->iPath);
        TInt err = KErrNotFound;
        w->iAppendBase = 0;
        if (j->iAppend) {
            err = w->iFile.Open(w->iFs, *j->iPath, EFileWrite | EFileShareAny);
            if (err == KErrNone) {
                TInt pos = 0;
                err = w->iFile.Seek(ESeekEnd, pos);
                w->iAppendBase = pos;
                if (err != KErrNone) w->iFile.Close();
            }
        }
        if (err == KErrNotFound)
            err = w->iFile.Replace(w->iFs, *j->iPath, EFileWrite | EFileShareAny);
        if (err != KErrNone) return err;
        w->iFileOpen = ETrue;
        w->iFlen = 0;
    }
    while (len > 0) {
        TInt n = KFileBuf - w->iFlen;
        if (n > (TInt)len) n = (TInt)len;
        Mem::Copy(w->iFbuf + w->iFlen, data, n);
        w->iFlen += n;
        data += n;
        len -= n;
        if (w->iFlen == KFileBuf) {
            TInt err = w->Flush();
            if (err != KErrNone) return err;
        }
    }
    return 0;
}

static int cb_progress(void* ctx, int phase, long done, long total)
{
    CWorker* w = W(ctx);
    TJob* j = w->iJob;
    j->iDone = (TInt)done;
    j->iTotal = (TInt)total;
    (void)phase;
    return w->ShouldAbort();
}

static void cb_log(void* ctx, const char* line)
{
    CWorker* w = W(ctx);
    if (StrStr(line, "reused")) w->iSawReuse = ETrue;
    if (StrStr(line, "new connection")) w->iSawReuse = EFalse;
}

void CWorker::SetupIo()
{
    Mem::FillZ(&iIo, sizeof iIo);
    iIo.ctx = this;
    iIo.connect = cb_connect;
    iIo.send = cb_send;
    iIo.recv = cb_recv;
    iIo.close = cb_close;
    iIo.entropy = cb_entropy;
    iIo.sink = cb_sink;
    iIo.progress = cb_progress;
    iIo.log = cb_log;
}

void CWorker::DropConn()
{
    if (iCtx && rtls_idle(iCtx)) rtls_drop(iCtx, &iIo);
}

static const char* Host(const char* aUrl, char* aBuf, TInt aCap)
{
    const char* p = StrStr(aUrl, "://");
    p = p ? p + 3 : aUrl;
    TInt i = 0;
    while (p[i] && p[i] != '/' && i + 1 < aCap) { aBuf[i] = p[i]; i++; }
    aBuf[i] = 0;
    return aBuf;
}

void CWorker::RunJob(TJob* aJob)
{
    iJob = aJob;
    iFileOpen = EFalse;
    iFlen = 0;
    iPreempted = EFalse;
    iSawReuse = EFalse;
    aJob->iBodyLen = 0;
    aJob->iDone = 0;
    aJob->iTotal = -1;
    if (rtls_idle(iCtx) && (!iConnUp || iConnIap != aJob->iIap)) DropConn();

    TTime now;
    now.UniversalTime();
    TDateTime dt = now.DateTime();
    unsigned long days = rtls_days_from_civil(dt.Year(), (TInt)dt.Month() + 1, dt.Day() + 1);
    unsigned long secs = dt.Hour() * 3600 + dt.Minute() * 60 + dt.Second();

    rtls_result* res = (rtls_result*)User::Alloc(sizeof(rtls_result));
    TInt code;
    TInt ms = 0;
    if (!res) {
        code = RTLS_E_NOMEM;
    } else {
        TTime t0, t1;
        t0.UniversalTime();
        rtls_req req;
        Mem::FillZ(&req, sizeof req);
        req.headers = aJob->iHeaders;
        req.body = aJob->iPost;
        req.body_len = (size_t)aJob->iPostLen;
        req.method = aJob->iPost ? "POST" : "GET";
        code = rtls_request(iCtx, aJob->iUrl, &req, &iIo, days, secs, res);
        t1.UniversalTime();
        ms = (TInt)(t1.MicroSecondsFrom(t0).Int64() / 1000);
    }
    TInt ferr = KErrNone;
    if (aJob->iPath) {
        if (code == RTLS_OK) {
            if (!iFileOpen) { unsigned char z = 0; ferr = cb_sink(this, &z, 0); }
            if (ferr == KErrNone) ferr = Flush();
            if (ferr == KErrNone && iFileOpen) ferr = iFile.Flush();
        }
        if (iFileOpen) {
            if (code != RTLS_OK && aJob->iAppend) { iFlen = 0; iFile.SetSize(iAppendBase); }
            iFile.Close();
            iFileOpen = EFalse;
        }
        if (code == RTLS_OK && ferr != KErrNone) { code = RTLS_E_WRITE; }
        if (code == RTLS_OK && res && aJob->iRangeFrom > 0 && res->http_status == 200) {
            // server ignored the Range and sent the whole file: undo the append
            RFile f;
            if (aJob->iAppend && f.Open(iFs, *aJob->iPath, EFileWrite | EFileShareAny) == KErrNone) {
                f.SetSize(iAppendBase);
                f.Close();
            }
            code = KNetErrRangeIgnored;
        }
        if (code != RTLS_OK && !aJob->iAppend) iFs.Delete(*aJob->iPath);
    }
    if (res) {
        aJob->iHttp = res->http_status;
        if (res->code == RTLS_E_HTTP && res->http_status) aJob->iHttp = res->http_status;
        aJob->iDone = (TInt)res->bytes;
        User::Free(res);
    }
    aJob->iErr = code;
    aJob->iMs = ms;
    aJob->iReused = iSawReuse;
    if (code == RTLS_E_IO || code == RTLS_E_TIMEOUT || code == RTLS_E_NET) { DropConn(); StopNet(); }

    char host[64];
    if (aJob->iPrio == KNetPrioThumb) {
        // thumbnails: one summary line per 20 (they come in bursts)
        iThumbN++;
        iThumbMs += ms;
        if (code != RTLS_OK) iThumbErr++;
        if (iThumbN % 20 == 0)
            LogF("net: thumbs %d done, %d failed, avg %d ms (last id %d err %d http %d)", iThumbN, iThumbErr,
                iThumbMs / 20, aJob->iId, code, aJob->iHttp);
        if (iThumbN % 20 == 0) iThumbMs = 0;
    } else if (!(code == RTLS_E_NET && iM->iOffline)) {     // offline: StartNet said it once
        LogF("net: id %d prio %d %s %s -> err %d http %d bytes %d ms %d %s%s", aJob->iId, aJob->iPrio,
            aJob->iPost ? "POST" : "GET", Host(aJob->iUrl, host, sizeof host), code, aJob->iHttp,
            aJob->iDone, ms, iSawReuse ? "reused" : "new-conn", iPreempted ? " PREEMPTED" : "");
    }

    iM->iLock.Wait();
    if (code == RTLS_E_CANCEL && iPreempted && !aJob->iCancel) {
        aJob->iRetries++;
        aJob->iBodyLen = 0;
        aJob->iState = ST_QUEUED;     // run again after the urgent ones
    } else {
        aJob->iState = ST_DELIVER;
    }
    iM->iLock.Signal();
    iJob = NULL;
}

static TJob* NextQueued(TNetImpl* aM)
{
    TJob* best = NULL;
    aM->iLock.Wait();
    for (TInt i = 0; i < KMaxJobs; i++) {
        TJob* j = &aM->iJobs[i];
        if (j->iState != ST_QUEUED) continue;
        if (!best || j->iPrio < best->iPrio || (j->iPrio == best->iPrio && j->iId < best->iId))
            best = j;
    }
    if (best) best->iState = ST_RUNNING;
    aM->iLock.Signal();
    return best;
}

// frees worker-heap bodies of delivered jobs and hands the slot back
static void Sweep(TNetImpl* aM)
{
    aM->iLock.Wait();
    for (TInt i = 0; i < KMaxJobs; i++) {
        TJob* j = &aM->iJobs[i];
        if (j->iState == ST_RELEASE) {
            User::Free(j->iBody);
            j->iBody = NULL; j->iBodyLen = 0; j->iBodyCap = 0;
            j->iState = ST_FREE;
        }
    }
    aM->iLock.Signal();
}

static void SignalUi(TNetImpl* aM, TRequestStatus* aStat)
{
    if (!aM->iSignalled) {
        aM->iSignalled = 1;
        aM->iUi.RequestComplete(aStat, KErrNone);
    }
}

struct TWorkerArg { TNetImpl* iM; TRequestStatus* iStat; };

static TInt WorkerMain(TAny* aArg)
{
    TWorkerArg arg = *(TWorkerArg*)aArg;
    TNetImpl* m = arg.iM;
    CTrapCleanup* cleanup = CTrapCleanup::New();
    CWorker* w = new CWorker;
    if (!cleanup || !w) return KErrNoMemory;
    Mem::FillZ(w, sizeof *w);
    w->iM = m;
    TInt err = w->iFs.Connect();
    if (err == KErrNone) err = w->iSs.Connect();
    if (err == KErrNone) err = w->iTimer.CreateLocal();
    w->iCtx = (rtls_ctx*)User::Alloc(rtls_ctx_size());
    w->iFbuf = (TUint8*)User::Alloc(KFileBuf);
    if (err == KErrNone && (!w->iCtx || !w->iFbuf)) err = KErrNoMemory;
    if (err == KErrNone) {
        rtls_init(w->iCtx);
        w->SetupIo();
        TUint32 seed[4] = { User::FastCounter(), Math::Random(), User::TickCount(), (TUint32)w };
        rtls_entropy_add(w->iCtx, seed, sizeof seed);
        LogF("net: worker up, ctx %d bytes", (TInt)rtls_ctx_size());
    } else {
        LogF("net: worker start failed %d", err);
    }
    for (;;) {
        Sweep(m);
        if (m->iQuit) break;
        TJob* j = NextQueued(m);
        if (!j) {
            if (m->iDropReq) { m->iDropReq = 0; w->DropConn(); w->StopNet(); LogLine("net: idle, connection closed"); continue; }
            m->iSem.Wait();
            continue;
        }
        if (err != KErrNone) {
            j->iErr = RTLS_E_NOMEM;
            m->iLock.Wait(); j->iState = ST_DELIVER; m->iLock.Signal();
        } else if (j->iCancel) {
            j->iErr = RTLS_E_CANCEL;
            m->iLock.Wait(); j->iState = ST_DELIVER; m->iLock.Signal();
        } else {
            w->RunJob(j);
        }
        SignalUi(m, arg.iStat);
    }
    // shutdown: free every body
    for (TInt i = 0; i < KMaxJobs; i++) { User::Free(m->iJobs[i].iBody); m->iJobs[i].iBody = NULL; }
    w->DropConn();
    w->StopNet();
    w->iSs.Close();
    w->iTimer.Close();
    w->iFs.Close();
    User::Free(w->iCtx);
    User::Free(w->iFbuf);
    delete w;
    delete cleanup;
    return KErrNone;
}

// ------------------------------------------------------------------ CNet (UI thread)

static TWorkerArg g_arg;   // read once by the worker at start

CNet* CNet::NewL(MNetObserver& aObserver)
{
    CNet* self = new (ELeave) CNet(aObserver);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
}

CNet::CNet(MNetObserver& aObserver) : CActive(EPriorityStandard), iObserver(aObserver) {}

void CNet::ConstructL()
{
    iImpl = (TNetImpl*)User::AllocL(sizeof(TNetImpl));
    Mem::FillZ(iImpl, sizeof(TNetImpl));
    iImpl->iNextId = 1;
    iImpl->iMaxBody = KNetMaxMemBody;
    iImpl->iOwner = this;
    User::LeaveIfError(iImpl->iLock.CreateLocal());
    User::LeaveIfError(iImpl->iSem.CreateLocal(0));
    User::LeaveIfError(iImpl->iUi.Open(RThread().Id()));
    CActiveScheduler::Add(this);
    iStatus = KRequestPending;
    SetActive();
    g_arg.iM = iImpl;
    g_arg.iStat = &iStatus;
    TBuf<24> name;
    name.Format(_L("RetroTubeNet%x"), (TInt)User::FastCounter() & 0xffff);
    User::LeaveIfError(iImpl->iThread.Create(name, WorkerMain, KWorkerStack, KWorkerHeapMin,
        KWorkerHeapMax, &g_arg, EOwnerProcess));
    iImpl->iThread.SetPriority(EPriorityLess);
    iImpl->iThread.Resume();
    iImpl->iThreadUp = ETrue;
}

CNet::~CNet()
{
    if (iImpl) {
        if (iImpl->iThreadUp) {
            iImpl->iQuit = 1;
            for (TInt i = 0; i < KMaxJobs; i++) iImpl->iJobs[i].iCancel = 1;
            iImpl->iSem.Signal();
            TRequestStatus st;
            iImpl->iThread.Logon(st);
            User::WaitForRequest(st);
            iImpl->iThread.Close();
        }
        for (TInt i = 0; i < KMaxJobs; i++) {
            TJob& j = iImpl->iJobs[i];
            User::Free(j.iUrl); User::Free(j.iHeaders); User::Free(j.iPost); delete j.iPath;
        }
        iImpl->iUi.Close();
        iImpl->iSem.Close();
        iImpl->iLock.Close();
        User::Free(iImpl);
    }
    CActive::Cancel();
}

void CNet::DoCancel()
{
    // the worker may still complete iStatus: it is already gone (joined) or never signals again
    if (iStatus == KRequestPending) {
        TRequestStatus* s = &iStatus;
        User::RequestComplete(s, KErrCancel);
    }
}

static void FreeJobBufs(TJob& j)
{
    User::Free(j.iUrl); j.iUrl = NULL;
    User::Free(j.iHeaders); j.iHeaders = NULL;
    User::Free(j.iPost); j.iPost = NULL;
    delete j.iPath; j.iPath = NULL;
}

void CNet::RunL()
{
    // re-arm FIRST, then clear the flag: the worker may signal again at any time after that
    HB_STAGE("net deliver");
    iStatus = KRequestPending;
    SetActive();
    iImpl->iSignalled = 0;
    for (;;) {
        TJob* j = NULL;
        iImpl->iLock.Wait();
        for (TInt i = 0; i < KMaxJobs; i++) {
            TJob* c = &iImpl->iJobs[i];
            if (c->iState == ST_DELIVER && (!j || c->iId < j->iId)) j = c;
        }
        iImpl->iLock.Signal();
        if (!j) break;
        if (!j->iCancel) {
            iImpl->iLastMs = j->iMs;
            iImpl->iLastReused = j->iReused;
            TPtrC8 body(j->iBody ? j->iBody : (const TUint8*)"", j->iBodyLen);
            TRAP_IGNORE(iObserver.NetDone(j->iId, j->iErr, j->iHttp, body));   // a leave must not reach the scheduler
        }
        FreeJobBufs(*j);
        iImpl->iLock.Wait();
        j->iState = ST_RELEASE;
        iImpl->iLock.Signal();
        iImpl->iSem.Signal();   // worker sweeps the slot
    }
}

TInt CNet::Queue(const TDesC8& aUrl, const TDesC8& aHeaders, const TDesC8* aBody,
    const TDesC* aPath, TBool aAppend, TInt aPrio, TInt aRangeFrom)
{
    if (aUrl.Length() >= RTLS_URL_MAX || aUrl.Length() == 0) return KErrArgument;
    if (aHeaders.Length() > KMaxHeaders || (aBody && aBody->Length() > KMaxPostBody)) return KErrTooBig;
    TJob* j = NULL;
    iImpl->iLock.Wait();
    for (TInt i = 0; i < KMaxJobs; i++)
        if (iImpl->iJobs[i].iState == ST_FREE) { j = &iImpl->iJobs[i]; break; }
    if (j) j->iState = ST_RELEASE + 1;   // reserved, invisible to the worker
    iImpl->iLock.Signal();
    if (!j) return KErrOverflow;
    // slot is ours: worker ignores states it does not know
    Mem::FillZ(j, sizeof *j);
    j->iState = ST_RELEASE + 1;
    TInt rl = aRangeFrom > 0 ? 40 : 0;
    j->iUrl = (char*)User::Alloc(aUrl.Length() + 1);
    j->iHeaders = (char*)User::Alloc(aHeaders.Length() + rl + 3);
    if (aBody && aBody->Length() > 0) {
        j->iPost = (TUint8*)User::Alloc(aBody->Length());
        j->iPostLen = aBody->Length();
    } else if (aBody) {
        j->iPost = (TUint8*)User::Alloc(1);   // POST with an empty body
    }
    if (aPath) j->iPath = new TFileName;
    if (!j->iUrl || !j->iHeaders || (aBody && !j->iPost) || (aPath && !j->iPath)) {
        FreeJobBufs(*j);
        iImpl->iLock.Wait(); j->iState = ST_FREE; iImpl->iLock.Signal();
        return KErrNoMemory;
    }
    CopyN(j->iUrl, aUrl);
    CopyN(j->iHeaders, aHeaders);
    if (aRangeFrom > 0) {
        TBuf8<48> r;
        if (aHeaders.Length() > 0) r.Append(_L8("\r\n"));
        r.Append(_L8("Range: bytes="));
        r.AppendNum(aRangeFrom);
        r.Append(_L8("-"));
        Mem::Copy(j->iHeaders + aHeaders.Length(), r.Ptr(), r.Length());
        j->iHeaders[aHeaders.Length() + r.Length()] = 0;
    }
    if (aBody && aBody->Length() > 0) Mem::Copy(j->iPost, aBody->Ptr(), aBody->Length());
    if (aPath) *j->iPath = *aPath;
    j->iAppend = aAppend;
    j->iRangeFrom = aRangeFrom;
    j->iPrio = aPrio;
    j->iIap = iImpl->iIap;
    j->iTotal = -1;
    iImpl->iLock.Wait();
    j->iId = iImpl->iNextId++;
    TInt id = j->iId;
    j->iState = ST_QUEUED;
    iImpl->iLock.Signal();
    iImpl->iSem.Signal();
    return id;
}

void CNet::DropIdleConn()
{
    if (Pending() > 0) return;
    iImpl->iDropReq = 1;
    iImpl->iSem.Signal();
}

TInt CNet::Get(const TDesC8& aUrl, const TDesC8& aHeaders, TInt aPrio)
{ return Queue(aUrl, aHeaders, NULL, NULL, EFalse, aPrio, 0); }

TInt CNet::Post(const TDesC8& aUrl, const TDesC8& aHeaders, const TDesC8& aBody, TInt aPrio)
{ return Queue(aUrl, aHeaders, &aBody, NULL, EFalse, aPrio, 0); }

TInt CNet::GetToFile(const TDesC8& aUrl, const TDesC8& aHeaders, const TDesC& aPath,
    TBool aAppend, TInt aPrio, TInt aRangeFrom)
{ return Queue(aUrl, aHeaders, NULL, &aPath, aAppend, aPrio, aRangeFrom); }

TInt CNet::GetThumb(const TDesC8& aUrl)
{ return Get(aUrl, KNullDesC8, KNetPrioThumb); }

void CNet::Cancel(TInt aId)
{
    iImpl->iLock.Wait();
    for (TInt i = 0; i < KMaxJobs; i++) {
        TJob& j = iImpl->iJobs[i];
        if (j.iId != aId) continue;
        if (j.iState == ST_QUEUED) {
            FreeJobBufs(j);
            j.iState = ST_FREE;          // never ran: nothing for the worker to free
        } else if (j.iState == ST_RUNNING || j.iState == ST_DELIVER) {
            j.iCancel = 1;               // suppressed on delivery
        }
        break;
    }
    iImpl->iLock.Signal();
}

void CNet::CancelAll(TInt aMaxPrio)
{
    TInt ids[KMaxJobs];
    TInt n = 0;
    iImpl->iLock.Wait();
    for (TInt i = 0; i < KMaxJobs; i++) {
        TJob& j = iImpl->iJobs[i];
        if ((j.iState == ST_QUEUED || j.iState == ST_RUNNING || j.iState == ST_DELIVER) && j.iPrio >= aMaxPrio)
            ids[n++] = j.iId;
    }
    iImpl->iLock.Signal();
    for (TInt k = 0; k < n; k++) Cancel(ids[k]);
}

TInt CNet::Progress(TInt aId, TInt& aDone, TInt& aTotal)
{
    TInt r = KErrNotFound;
    iImpl->iLock.Wait();
    for (TInt i = 0; i < KMaxJobs; i++) {
        TJob& j = iImpl->iJobs[i];
        if (j.iId == aId && j.iState != ST_FREE) { aDone = j.iDone; aTotal = j.iTotal; r = KErrNone; break; }
    }
    iImpl->iLock.Signal();
    return r;
}

void CNet::SetIap(TInt aIap) { iImpl->iIap = aIap; }
void CNet::SetMaxBody(TInt aBytes) { iImpl->iMaxBody = aBytes; }
TInt CNet::LastMs() const { return iImpl->iLastMs; }
TBool CNet::LastReused() const { return iImpl->iLastReused; }
TBool CNet::Offline() const { return iImpl->iOffline != 0; }
void CNet::RetryNow() { iImpl->iRetryNow = 1; iImpl->iOffline = 0; }

TInt CNet::Pending() const
{
    TInt n = 0;
    iImpl->iLock.Wait();
    for (TInt i = 0; i < KMaxJobs; i++) {
        TInt st = iImpl->iJobs[i].iState;
        if (st == ST_QUEUED || st == ST_RUNNING || st == ST_DELIVER) n++;
    }
    iImpl->iLock.Signal();
    return n;
}
