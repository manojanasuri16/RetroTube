// vfetch: see vfetch.h
#include "vfetch.h"
#include "textconv.h"
#include "log.h"

_LIT(KYtDirF, "F:\\YT\\");
_LIT(KYtDirE, "E:\\YT\\");
_LIT(KCacheSub, "cache\\");
_LIT(KTmpSub, "tmp\\");

// ------------------------------------------------------------------ file glue for core/mp4
class CRtFileSource : public CBase, public yt::Mp4Source
{
public:
    static CRtFileSource* NewL(RFs& aFs, const TDesC& aPath)
    {
        CRtFileSource* s = new (ELeave) CRtFileSource;
        CleanupStack::PushL(s);
        User::LeaveIfError(s->iFile.Open(aFs, aPath, EFileRead | EFileShareReadersOnly));
        User::LeaveIfError(s->iFile.Size(s->iSize));
        CleanupStack::Pop(s);
        return s;
    }
    ~CRtFileSource() { iFile.Close(); }
    yt::U64 Size() { return (yt::U64)iSize; }
    bool ReadAt(yt::U64 aPos, void* aBuf, size_t aLen)
    {
        if (aPos + aLen > (yt::U64)iSize) return false;
        TPtr8 p((TUint8*)aBuf, 0, (TInt)aLen);
        if (iFile.Read((TInt)aPos, p, (TInt)aLen) != KErrNone) return false;
        return p.Length() == (TInt)aLen;
    }
private:
    CRtFileSource() : iSize(0) {}
    RFile iFile;
    TInt iSize;
};

class CRtFileSink : public CBase, public yt::Mp4Sink
{
public:
    static CRtFileSink* NewL(RFs& aFs, const TDesC& aPath)
    {
        CRtFileSink* s = new (ELeave) CRtFileSink;
        CleanupStack::PushL(s);
        User::LeaveIfError(s->iFile.Replace(aFs, aPath, EFileWrite | EFileShareExclusive));
        s->iOpen = ETrue;
        s->iBuf = (TUint8*)User::AllocL(KBuf);
        CleanupStack::Pop(s);
        return s;
    }
    ~CRtFileSink() { Close(); User::Free(iBuf); }
    bool Write(const void* aData, size_t aLen)
    {
        const TUint8* p = (const TUint8*)aData;
        while (aLen > 0 && iErr == KErrNone) {
            if (iUsed == KBuf) { Flush(); continue; }
            TInt n = KBuf - iUsed;
            if ((size_t)n > aLen) n = (TInt)aLen;
            Mem::Copy(iBuf + iUsed, p, n);
            iUsed += n;
            p += n;
            aLen -= n;
        }
        return iErr == KErrNone;
    }
    // flushes and closes; returns the first write error
    TInt Close()
    {
        if (!iOpen) return iErr;
        Flush();
        if (iErr == KErrNone) iErr = iFile.Flush();
        iFile.Close();
        iOpen = EFalse;
        return iErr;
    }
private:
    enum { KBuf = 0x10000 };
    CRtFileSink() : iBuf(NULL), iUsed(0), iErr(KErrNone), iOpen(EFalse) {}
    void Flush()
    {
        if (iUsed && iErr == KErrNone) iErr = iFile.Write(TPtrC8(iBuf, iUsed));
        iUsed = 0;
    }
    RFile iFile;
    TUint8* iBuf;
    TInt iUsed;
    TInt iErr;
    TBool iOpen;
};

// ------------------------------------------------------------------ setup
CVideoFetch* CVideoFetch::NewL(CNetHub& aHub, CYtSession& aSession, RFs& aFs, MVideoFetchObserver& aObs)
{
    CVideoFetch* f = new (ELeave) CVideoFetch(aHub, aSession, aFs, aObs);
    CleanupStack::PushL(f);
    f->ConstructL();
    CleanupStack::Pop(f);
    return f;
}

CVideoFetch::CVideoFetch(CNetHub& aHub, CYtSession& aSession, RFs& aFs, MVideoFetchObserver& aObs)
    : iHub(aHub), iSess(aSession), iFs(aFs), iObs(aObs), iState(EIdle), iMaxHeight(360), iKeep(EFalse),
      iClient(0), iTag(0), iNextTag(1), iHeight(0), iPos(0), iLen(0), iRetries(0), iFirstPiece(ETrue),
      iIdle(NULL), iVs(NULL), iAs(NULL), iSink(NULL), iVt(NULL), iAt(NULL), iMux(NULL), iDoneCb(NULL),
      iDoneErr(KErrNone), iLastPermille(-1)
{
}

void CVideoFetch::ConstructL()
{
    iIdle = CIdle::NewL(CActive::EPriorityIdle);
    iDoneCb = new (ELeave) CAsyncCallBack(TCallBack(DoneCb, this), CActive::EPriorityStandard);
}

CVideoFetch::~CVideoFetch()
{
    Cancel();
    delete iIdle;
    delete iDoneCb;
    iQualities.Close();
}

void CVideoFetch::YtDir(RFs& aFs, TDes& aDir)
{
    TVolumeInfo v;
    aDir = aFs.Volume(v, EDriveF) == KErrNone ? KYtDirF() : KYtDirE();
}

void CVideoFetch::PiecePath(TBool aVideo, TDes& aPath)
{
    YtDir(iFs, aPath);
    aPath.Append(KTmpSub);
    TBuf<16> id;
    id.Copy(iVid);
    aPath.Append(id);
    aPath.Append(aVideo ? _L(".v") : _L(".a"));
}

void CVideoFetch::FinalPath(TInt aHeight, TDes& aPath)
{
    aPath = iDir;
    TBuf<16> id;
    id.Copy(iVid);
    aPath.Append(id);
    aPath.AppendFormat(_L("_%dp.mp4"), aHeight);
}

TInt CVideoFetch::FileSize(const TDesC& aPath)
{
    TEntry e;
    return iFs.Entry(aPath, e) == KErrNone ? e.iSize : -1;
}

TBool CVideoFetch::FindLocal(const TDesC8& aVideoId, TInt aMaxHeight, TDes& aPath)
{
    static const TInt KH[] = { 1080, 720, 480, 360, 240, 144 };
    TFileName base;
    YtDir(iFs, base);
    TBuf<16> id;
    id.Copy(aVideoId.Left(16));
    for (TInt pass = 0; pass < 2; pass++) {
        for (TUint i = 0; i < sizeof(KH) / sizeof(KH[0]); i++) {
            if (pass == 1 && KH[i] > aMaxHeight) continue;     // a download is used at any height
            aPath = base;
            if (pass == 1) aPath.Append(KCacheSub);
            aPath.Append(id);
            aPath.AppendFormat(_L("_%dp.mp4"), KH[i]);
            if (FileSize(aPath) > 0) return ETrue;
        }
    }
    aPath.Zero();
    return EFalse;
}

// ------------------------------------------------------------------ start / cancel
TInt CVideoFetch::Start(const TDesC8& aVideoId, TInt aMaxHeight, TBool aKeep)
{
    if (iState != EIdle) return KErrInUse;
    if (aVideoId.Length() == 0 || aVideoId.Length() > iVid.MaxLength()) return KErrArgument;
    iVid = aVideoId;
    iMaxHeight = aMaxHeight > 0 ? aMaxHeight : 360;
    iKeep = aKeep;
    iClient = 0;
    iHeight = 0;
    iLastPermille = -1;
    iV = yt::VFormat();
    iA = yt::VFormat();
    iOut.Zero();
    iQualities.Reset();
    YtDir(iFs, iDir);
    if (!iKeep) iDir.Append(KCacheSub);
    TInt e = iFs.MkDirAll(iDir);
    if (e != KErrNone && e != KErrAlreadyExists) { LogF("vfetch: mkdir %d", e); return e; }
    TFileName tmp;
    YtDir(iFs, tmp);
    tmp.Append(KTmpSub);
    e = iFs.MkDirAll(tmp);
    if (e != KErrNone && e != KErrAlreadyExists) return e;
    if (!iKeep) TrimCache();
    // already on the card: done at once (asynchronously)
    TFileName have;
    if (FindLocal(iVid, iMaxHeight, have)) {
        iState = EJoin;                 // busy until the callback
        iOut = have;
        LogLine("vfetch: on the card already");
        Finish(KErrNone, KNullDesC);
        return KErrNone;
    }
    LogF("vfetch: start, max %dp, keep %d", iMaxHeight, iKeep);
    iState = ESession;
    iSess.Ensure(*this);
    return KErrNone;
}

void CVideoFetch::Cancel()
{
    if (iState == EIdle) return;
    if (iTag) { iHub.CancelTag(*this, iTag); iTag = 0; }
    iSess.Forget(*this);
    iIdle->Cancel();
    iDoneCb->Cancel();
    TBool half = iSink != NULL;         // a join in progress leaves a half-written file
    CloseJoin();
    TFileName p;
    PiecePath(ETrue, p); iFs.Delete(p);
    PiecePath(EFalse, p); iFs.Delete(p);
    if (half && iOut.Length()) iFs.Delete(iOut);
    iState = EIdle;
    LogLine("vfetch: cancelled");
}

// keep the newest KCacheKeep watched videos
void CVideoFetch::TrimCache()
{
    CDir* list = NULL;
    TFileName pat(iDir);
    pat.Append(_L("*.mp4"));
    if (iFs.GetDir(pat, KEntryAttNormal, ESortByDate | EDescending, list) != KErrNone || !list) return;
    for (TInt i = KCacheKeep - 1; i < list->Count(); i++) {   // room for the one about to come
        TFileName p(iDir);
        p.Append((*list)[i].iName);
        iFs.Delete(p);
    }
    delete list;
}

// ------------------------------------------------------------------ player request
void CVideoFetch::SessionReady(TInt aErr)
{
    if (iState != ESession) return;
    if (aErr != KErrNone) LogF("vfetch: no session (%d), trying without", aErr);
    SendPlayer();
}

void CVideoFetch::SendPlayer()
{
    const yt::Vec<yt::Client>& cl = yt::DefaultClients();
    if (iClient >= (TInt)cl.size()) {
        Finish(KErrNotSupported, _L("No playable H.264 stream for this video"));
        return;
    }
    iState = EPlayer;
    const yt::Client& c = cl[iClient];
    iUa = c.ua;
    LogF("vfetch: player client %d", iClient);
    yt::Request r = yt::VPlayerRequest(iSess.S(), c, tc::Str8(iVid));
    iTag = iNextTag++;
    TInt id = iHub.Send(*this, iTag, r, KNetPrioUser);
    if (id <= 0) { iTag = 0; Finish(id < 0 ? id : KErrGeneral, _L("Cannot start the network request")); }
    Progress();
}

void CVideoFetch::NextClient(const char* aWhy)
{
    LogF("vfetch: client %d: %s", iClient, aWhy);
    iClient++;
    SendPlayer();
}

void CVideoFetch::NetReply(TInt aTag, TInt aErr, TInt aHttp, const TDesC8& aBody)
{
    if (aTag != iTag) return;
    iTag = 0;
    if (iState == EPlayer) PlayerReply(aErr, aHttp, aBody);
    else if (iState == EVideo || iState == EAudio) ChunkReply(aErr, aHttp);
}

void CVideoFetch::PlayerReply(TInt aErr, TInt aHttp, const TDesC8& aBody)
{
    if (aErr != KErrNone) {
        LogF("vfetch: player failed net %d http %d", aErr, aHttp);
        if (aErr == -14) { Finish(aErr, _L("No network connection")); return; }
        NextClient("request failed");
        return;
    }
    yt::VPlayer p;
    if (!yt::ParseVPlayer(tc::Str8(aBody), p)) { NextClient("unreadable answer"); return; }
    if (p.status != "OK") {
        TBuf<100> m;
        tc::ToUtf16(p.reason.empty() ? p.status : p.reason, m);
        LogF("vfetch: status not OK");
        if (iClient + 1 >= (TInt)yt::DefaultClients().size()) {
            Finish(KErrNotSupported, m.Length() ? (const TDesC&)m : (const TDesC&)_L("This video cannot be played"));
            return;
        }
        NextClient("status not OK");
        return;
    }
    if (p.live) { Finish(KErrNotSupported, _L("Live streams are not supported yet")); return; }
    yt::Vec<int> hs;
    yt::Qualities(p, hs);
    iQualities.Reset();
    for (size_t i = 0; i < hs.size(); i++) iQualities.Append(hs[i]);
    if (!yt::PickStreams(p, iMaxHeight, 30, iV, iA)) { NextClient("no H.264 + AAC pair"); return; }
    iHeight = iV.height;
    LogF("vfetch: itag %d (%dp %dfps, %d bytes) + itag %d (%d bytes)", iV.itag, iV.height, iV.fps,
         (TInt)iV.length, iA.itag, (TInt)iA.length);
    if (iV.length <= 0 || iA.length <= 0) { NextClient("stream length unknown"); return; }
    // a watch that finds a downloaded copy at this height uses it
    FinalPath(iHeight, iOut);
    if (FileSize(iOut) > 0) { Finish(KErrNone, KNullDesC); return; }
    iState = EVideo;
    iPos = 0;
    iLen = (TInt)iV.length;
    iRetries = 0;
    iFirstPiece = ETrue;
    SendChunk();
}

// ------------------------------------------------------------------ download
void CVideoFetch::SendChunk()
{
    const yt::VFormat& f = iState == EVideo ? iV : iA;
    TInt end = iPos + KChunk;
    if (end > iLen) end = iLen;
    TBuf8<40> r;
    r.Format(_L8("&range=%d-%d"), iPos, end - 1);
    yt::Str url = f.url + tc::Str8(r);
    yt::Str hdr = "User-Agent: " + iUa;
    TFileName path;
    PiecePath(iState == EVideo, path);
    iTag = iNextTag++;
    TInt id = iHub.GetToFile(*this, iTag, url, hdr, path, iPos > 0, KNetPrioPlayback);
    if (id <= 0) { iTag = 0; Finish(id < 0 ? id : KErrGeneral, _L("Cannot start the download")); }
}

void CVideoFetch::ChunkReply(TInt aErr, TInt aHttp)
{
    TFileName path;
    PiecePath(iState == EVideo, path);
    TInt have = FileSize(path);
    if (aErr != KErrNone || have <= iPos) {
        LogF("vfetch: piece at %d failed net %d http %d", iPos, aErr, aHttp);
        if (aErr == -14) { Finish(aErr, _L("No network connection")); return; }
        if (iFirstPiece && iState == EVideo && (aHttp == 403 || aHttp == 404)) {
            iFs.Delete(path);
            NextClient("first piece refused");
            return;
        }
        if (++iRetries > 2) {
            TBuf<80> m;
            if (aHttp) m.Format(_L("Download failed (HTTP %d)"), aHttp);
            else m.Format(_L("Download failed (%d)"), aErr);
            Finish(aErr ? aErr : KErrGeneral, m);
            return;
        }
        if (have >= 0 && have < iPos) iPos = have;      // a cut-back append: resume from what is there
        SendChunk();
        return;
    }
    iRetries = 0;
    iFirstPiece = EFalse;
    iPos = have;
    Progress();
    if (iPos < iLen) { SendChunk(); return; }
    if (iState == EVideo) {
        iState = EAudio;
        iPos = 0;
        iLen = (TInt)iA.length;
        iFirstPiece = ETrue;
        SendChunk();
        return;
    }
    TRAPD(err, StartJoinL());
    if (err != KErrNone) { LogF("vfetch: join start %d", err); Finish(err, _L("Cannot join the video and its sound")); }
}

// ------------------------------------------------------------------ join
void CVideoFetch::StartJoinL()
{
    iState = EJoin;
    LogLine("vfetch: join");
    TFileName vp, ap;
    PiecePath(ETrue, vp);
    PiecePath(EFalse, ap);
    iVs = CRtFileSource::NewL(iFs, vp);
    iAs = CRtFileSource::NewL(iFs, ap);
    iVt = new (ELeave) yt::Mp4Track;
    iAt = new (ELeave) yt::Mp4Track;
    yt::Str err;
    if (!yt::Mp4ReadFragmented(*iVs, *iVt, err) || !yt::Mp4ReadFragmented(*iAs, *iAt, err)) {
        LogF("vfetch: read failed: %s", err.c_str());
        User::Leave(KErrCorrupt);
    }
    FinalPath(iHeight, iOut);
    iSink = CRtFileSink::NewL(iFs, iOut);
    iMux = new (ELeave) yt::Mp4Muxer;
    if (!iMux->Start(*iVs, *iVt, *iAs, *iAt, *iSink, err)) {
        LogF("vfetch: mux start failed: %s", err.c_str());
        User::Leave(KErrCorrupt);
    }
    iIdle->Start(TCallBack(JoinCb, this));
}

TInt CVideoFetch::JoinCb(TAny* aSelf) { return ((CVideoFetch*)aSelf)->JoinStep(); }

TInt CVideoFetch::JoinStep()
{
    yt::Str err;
    int r = iMux->Step(KMuxStep, err);
    if (r > 0) { Progress(); return 1; }
    TInt e = iSink->Close();
    if (r < 0 || e != KErrNone) {
        LogF("vfetch: mux failed (%d): %s", e, err.c_str());
        Finish(r < 0 ? KErrCorrupt : e, _L("Cannot join the video and its sound"));
        return 0;
    }
    LogF("vfetch: joined, %d bytes", (TInt)iMux->OutputSize());
    Finish(KErrNone, KNullDesC);
    return 0;
}

void CVideoFetch::CloseJoin()
{
    if (iSink) iSink->Close();
    delete iMux; iMux = NULL;
    delete iSink; iSink = NULL;
    delete iVt; iVt = NULL;
    delete iAt; iAt = NULL;
    delete iVs; iVs = NULL;
    delete iAs; iAs = NULL;
}

// ------------------------------------------------------------------ progress / finish
void CVideoFetch::Progress()
{
    TInt stage = EFetchResolve;
    TInt pm = 0;
    TInt64 total = (TInt64)iV.length + (TInt64)iA.length;
    if ((iState == EVideo || iState == EAudio) && total > 0) {
        stage = EFetchDownload;
        TInt64 done = iState == EVideo ? (TInt64)iPos : (TInt64)iV.length + iPos;
        pm = 20 + (TInt)(done * 880 / total);
    } else if (iState == EJoin && iMux && iMux->Total() > 0) {
        stage = EFetchJoin;
        pm = 900 + (TInt)((TInt64)iMux->Done() * 100 / (TInt64)iMux->Total());
    }
    if (pm == iLastPermille) return;
    iLastPermille = pm;
    iObs.FetchProgress(stage, pm);
}

void CVideoFetch::Finish(TInt aErr, const TDesC& aMsg)
{
    if (iTag) { iHub.CancelTag(*this, iTag); iTag = 0; }
    iIdle->Cancel();
    TBool half = iSink != NULL;
    CloseJoin();
    TFileName p;
    PiecePath(ETrue, p); iFs.Delete(p);
    PiecePath(EFalse, p); iFs.Delete(p);
    if (aErr != KErrNone && half && iOut.Length()) iFs.Delete(iOut);
    iDoneErr = aErr;
    iDoneMsg = aMsg.Left(iDoneMsg.MaxLength());
    if (aErr != KErrNone) LogF("vfetch: failed %d", aErr);
    iState = EJoin;                     // still busy until the callback hands it over
    iDoneCb->CallBack();
}

TInt CVideoFetch::DoneCb(TAny* aSelf)
{
    CVideoFetch* f = (CVideoFetch*)aSelf;
    f->iState = EIdle;
    TFileName path;
    if (f->iDoneErr == KErrNone) path = f->iOut;
    TBuf<120> msg(f->iDoneMsg);
    f->iObs.FetchDone(f->iDoneErr, path, msg);   // may Start() the next job
    return 0;
}
