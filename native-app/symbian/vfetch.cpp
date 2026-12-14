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
        User::LeaveIfError(s->iFile.Open(aFs, aPath, EFileRead | EFileShareAny));   // the net worker may be appending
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

// RFs::Delete takes no wildcards; a file still open elsewhere stays (quietly)
static void DeleteMatching(RFs& aFs, const TDesC& aPattern)
{
    CFileMan* fm = NULL;
    TRAPD(err, fm = CFileMan::NewL(aFs));
    if (err != KErrNone) return;
    fm->Delete(aPattern);
    delete fm;
}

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
      iDoneErr(KErrNone), iLastPermille(-1), iCur(0), iSeg(0), iStartAtMs(0), iTotalMs(0), iPlayFrom(0),
      iWinN(0), iWinShown(EFalse), iWaiting(EFalse), iLastSent(EFalse), iNextReady(EFalse), iNextLast(EFalse),
      iNextStartMs(0), iNextEndMs(0), iCurEndMs(0), iPlayPosMs(0), iSeekMs(-1), iOpenOffsetMs(0)
{
    for (TInt k = 0; k < 2; k++) {
        iTr[k] = NULL;
        iIx[k] = NULL;
        Mem::FillZ(&iDl[k], sizeof(TTrackDl));
    }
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
TInt CVideoFetch::Start(const TDesC8& aVideoId, TInt aMaxHeight, TBool aKeep, TInt aStartMs)
{
    if (iState != EIdle) return KErrInUse;
    iStartAtMs = aStartMs > 0 ? aStartMs : 0;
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
    if (!aKeep) {           // windows of an earlier watch (one may still be open: that fails quietly)
        TFileName w(tmp);
        w.Append(_L("*.w?.mp4"));
        DeleteMatching(iFs, w);
    }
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
    TBool half = iSink != NULL && iState != EStream;   // a join in progress leaves a half-written file
    if (iState == EStream) StopWindowMux();
    CloseJoin();
    TFileName p;
    PiecePath(ETrue, p); iFs.Delete(p);
    PiecePath(EFalse, p); iFs.Delete(p);
    DeleteStreamFiles();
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
    else if (iState == EStream) StreamReply(aErr, aHttp);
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
    iTotalMs = p.lengthSecs > 0 ? (TInt)p.lengthSecs * 1000 : (TInt)iV.durationMs;
    if (!iKeep) { StartStream(); return; }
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
    if (iState == EStream) {        // buffering: how much of the first window has arrived
        if (!iWaiting) return;
        TInt from = iSeekMs >= 0 ? iSeekMs : iPlayPosMs;
        TInt have = BufferedMs() - from;
        pm = Max(0, Min(1000, have * 1000 / KFirstWindowMs));
        if (pm == iLastPermille) return;
        iLastPermille = pm;
        iObs.FetchProgress(EFetchDownload, pm);
        return;
    }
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
    TBool half = iSink != NULL && iState != EStream;
    if (iState == EStream) StopWindowMux();
    CloseJoin();
    TFileName p;
    PiecePath(ETrue, p); iFs.Delete(p);
    PiecePath(EFalse, p); iFs.Delete(p);
    DeleteStreamFiles();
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

// ------------------------------------------------------------------ streaming (a watch)
// See vfetch.h. One request at a time: the track that has arrived less far (in time) goes
// next, so a window can be cut wherever both are complete.
void CVideoFetch::SegPath(TInt aTrack, TDes& aPath)
{
    YtDir(iFs, aPath);
    aPath.Append(KTmpSub);
    TBuf<16> id;
    id.Copy(iVid);
    aPath.Append(id);
    aPath.AppendFormat(aTrack == 0 ? _L(".sv%d") : _L(".sa%d"), iSeg);   // not .v / .a: a download of the same video may run
}

void CVideoFetch::DeleteStreamFiles()
{
    for (TInt k = 0; k < 2; k++) {
        delete iTr[k]; iTr[k] = NULL;
        delete iIx[k]; iIx[k] = NULL;
    }
    if (iVid.Length() == 0) return;
    TFileName p;
    YtDir(iFs, p);
    p.Append(KTmpSub);
    TBuf<16> id;
    id.Copy(iVid);
    p.Append(id);
    TFileName v(p), a(p);
    v.Append(_L(".sv*"));
    a.Append(_L(".sa*"));
    DeleteMatching(iFs, v);
    DeleteMatching(iFs, a);
}

void CVideoFetch::StartStream()
{
    iState = EStream;
    DeleteStreamFiles();
    iSeg = 0;
    for (TInt k = 0; k < 2; k++) {
        Mem::FillZ(&iDl[k], sizeof(TTrackDl));
        iDl[k].iSrcLen = (TInt)(k ? iA.length : iV.length);
    }
    iPlayFrom = 0;
    iWinShown = EFalse;
    iWaiting = ETrue;
    iLastSent = EFalse;
    iNextReady = EFalse;
    iCurEndMs = iPlayPosMs = 0;
    iSeekMs = -1;
    iOpenOffsetMs = 0;
    iRetries = 0;
    iFirstPiece = ETrue;
    LogF("vfetch: stream, %d ms, start at %d", iTotalMs, iStartAtMs);
    SendStreamPiece();
    Progress();
}

TInt CVideoFetch::BufferedMs() const
{
    if (!iTr[0] || !iTr[1]) return 0;
    yt::U64 v = yt::Mp4EndMs(*iTr[0]), a = yt::Mp4EndMs(*iTr[1]);
    if (iDl[0].iDone) v = 0x7FFFFFFF;
    if (iDl[1].iDone) a = 0x7FFFFFFF;
    yt::U64 m = v < a ? v : a;
    return m > 0x7FFFFFFF ? 0x7FFFFFFF : (TInt)m;
}

void CVideoFetch::SendStreamPiece()
{
    if (iState != EStream || iTag) return;
    if (iDl[0].iDone && iDl[1].iDone) return;
    TInt k;
    if (iDl[0].iDone) k = 1;
    else if (iDl[1].iDone) k = 0;
    else if (!iTr[0]) k = 0;
    else if (!iTr[1]) k = 1;
    else k = yt::Mp4EndMs(*iTr[1]) < yt::Mp4EndMs(*iTr[0]) ? 1 : 0;
    // far enough ahead of the player: wait (saves data when the video is left early)
    if (iWinShown && iTr[0] && iTr[1] && iSeekMs < 0 && BufferedMs() > iPlayPosMs + KAheadMs) return;
    TTrackDl& d = iDl[k];
    TInt chunk = iWinShown ? KChunk : KFirstChunk;
    TInt end = d.iSrcPos + chunk;
    if (end > d.iSrcLen) end = d.iSrcLen;
    const yt::VFormat& f = k == 0 ? iV : iA;
    TBuf8<40> r;
    r.Format(_L8("&range=%d-%d"), d.iSrcPos, end - 1);
    yt::Str url = f.url + tc::Str8(r);
    yt::Str hdr = "User-Agent: " + iUa;
    TFileName path;
    SegPath(k, path);
    iCur = k;
    iTag = iNextTag++;
    TInt id = iHub.GetToFile(*this, iTag, url, hdr, path, d.iFileLen > 0, KNetPrioPlayback);
    if (id <= 0) { iTag = 0; Finish(id < 0 ? id : KErrGeneral, _L("Cannot start the download")); }
}

void CVideoFetch::StreamReply(TInt aErr, TInt aHttp)
{
    TInt k = iCur;
    TTrackDl& d = iDl[k];
    TFileName path;
    SegPath(k, path);
    TInt have = FileSize(path);
    if (aErr != KErrNone || have <= d.iFileLen) {
        LogF("vfetch: stream piece %d at %d failed net %d http %d", k, d.iSrcPos, aErr, aHttp);
        if (aErr == -14) { Finish(aErr, _L("No network connection")); return; }
        if (iFirstPiece && k == 0 && d.iSrcPos == 0 && (aHttp == 403 || aHttp == 404)) {
            DeleteStreamFiles();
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
        if (have >= 0 && have < d.iFileLen) {          // cut back: go on from what is there
            d.iFileLen = have;
            d.iSrcPos = have + d.iShift;
        }
        SendStreamPiece();
        return;
    }
    iRetries = 0;
    iFirstPiece = EFalse;
    d.iFileLen = have;
    d.iSrcPos = have + d.iShift;
    if (d.iSrcPos >= d.iSrcLen) { d.iDone = ETrue; LogF("vfetch: stream %d complete", k); }
    ParseTrack(k);
    // the first answers carry the index: a Start at a position seeks once both are known
    if (iStartAtMs > 0 && iIx[0] && iIx[1]) {
        TInt ms = iStartAtMs;
        iStartAtMs = 0;
        SeekStream(ms);
        return;
    }
    if (iStartAtMs > 0 && iTr[0] && iTr[1] && (!iIx[0] || !iIx[1])) {
        iSeekMs = iStartAtMs;           // no index: wait until the download gets there
        iStartAtMs = 0;
    }
    ConsiderWindow();
    Progress();
    SendStreamPiece();
}

void CVideoFetch::ParseTrack(TInt aTrack)
{
    TFileName path;
    SegPath(aTrack, path);
    CRtFileSource* src = NULL;
    TRAPD(err, src = CRtFileSource::NewL(iFs, path));
    if (err != KErrNone) { LogF("vfetch: open %d for reading: %d", aTrack, err); return; }
    yt::Mp4Track* t = new yt::Mp4Track;
    yt::Str e;
    if (t && yt::Mp4ReadFragmented(*src, *t, e, (yt::U64)iDl[aTrack].iShift)) {
        delete iTr[aTrack];
        iTr[aTrack] = t;
    } else {
        if (iDl[aTrack].iFileLen > 0x200000) LogF("vfetch: read %d: %s", aTrack, e.c_str());
        delete t;
    }
    if (!iIx[aTrack]) {
        yt::Mp4Index* ix = new yt::Mp4Index;
        if (ix && yt::Mp4ReadIndex(*src, *ix, e)) {
            iIx[aTrack] = ix;
            LogF("vfetch: index %d: %d fragments, %d ms", aTrack, (TInt)ix->refs.size(), (TInt)ix->TotalMs());
            if (aTrack == 0 && iTotalMs <= 0) iTotalMs = (TInt)ix->TotalMs();
        } else delete ix;
    }
    delete src;
}

// Joins the next window when it is time: the first one (and after a seek) once a few seconds
// have arrived; later ones shortly before the playing window ends, with all that has arrived.
void CVideoFetch::ConsiderWindow()
{
    if (iState != EStream || iMux || iNextReady || iLastSent || !iTr[0] || !iTr[1]) return;
    const yt::Mp4Track& v = *iTr[0];
    if (v.samples.empty()) return;
    if (iSeekMs >= 0) {
        if ((yt::U64)iSeekMs >= yt::Mp4EndMs(v) && !iDl[0].iDone) return;     // not here yet
        size_t from = yt::Mp4SyncAtOrBefore(v, (yt::U64)iSeekMs);
        TInt st = (from == 0 && v.samples[0].dts == 0) ? 0 : (TInt)yt::Mp4SampleMs(v, from);
        iPlayFrom = from;
        iOpenOffsetMs = Max(0, iSeekMs - st);
        iSeekMs = -1;
    }
    if (iPlayFrom >= v.samples.size() && !iDl[0].iDone) return;
    TBool all = iDl[0].iDone && iDl[1].iDone;
    yt::Mp4Window w;
    TInt minMs = !iWinShown ? KFirstWindowMs : KWindowMs;
    if (!yt::Mp4PlanWindow(v, *iTr[1], iPlayFrom, all, (yt::U64)minMs, w)) return;
    if (iWinShown && !iWaiting) {
        // the player is busy: start this one when the playing window nears its end, with a
        // lead for joining it (about 2 MB a second on the card)
        yt::U64 bytes = 0;
        for (size_t i = 0; i < w.vn; i++) bytes += v.samples[w.v0 + i].size;
        TInt lead = 6000 + (TInt)(bytes / 2000);
        if (iCurEndMs - iPlayPosMs > lead && !w.last) return;
    }
    TRAPD(err, StartWindowL(w));
    if (err != KErrNone) {
        LogF("vfetch: window start %d", err);
        StopWindowMux();
        Finish(err, _L("Cannot prepare the video"));
    }
}

void CVideoFetch::StartWindowL(const yt::Mp4Window& aWin)
{
    iWin = aWin;
    iVt = new (ELeave) yt::Mp4Track;
    iAt = new (ELeave) yt::Mp4Track;
    yt::Mp4Slice(*iTr[0], aWin.v0, aWin.vn, *iVt);
    yt::Mp4Slice(*iTr[1], aWin.a0, aWin.an, *iAt);
    TFileName vp, ap;
    SegPath(0, vp);
    SegPath(1, ap);
    iVs = CRtFileSource::NewL(iFs, vp);
    iAs = CRtFileSource::NewL(iFs, ap);
    YtDir(iFs, iNextPath);
    iNextPath.Append(KTmpSub);
    TBuf<16> id;
    id.Copy(iVid);
    iNextPath.Append(id);
    iNextPath.AppendFormat(_L(".w%d.mp4"), iWinN % 3);
    iWinN++;
    iSink = CRtFileSink::NewL(iFs, iNextPath);
    iMux = new (ELeave) yt::Mp4Muxer;
    yt::Str err;
    if (!iMux->Start(*iVs, *iVt, *iAs, *iAt, *iSink, err)) {
        LogF("vfetch: window mux failed: %s", err.c_str());
        User::Leave(KErrCorrupt);
    }
    LogF("vfetch: window %d: %d-%d ms, %d+%d samples%s", iWinN, (TInt)aWin.startMs, (TInt)aWin.endMs,
         (TInt)aWin.vn, (TInt)aWin.an, aWin.last ? ", last" : "");
    iIdle->Start(TCallBack(WinCb, this));
}

TInt CVideoFetch::WinCb(TAny* aSelf) { return ((CVideoFetch*)aSelf)->WinStep(); }

TInt CVideoFetch::WinStep()
{
    yt::Str err;
    int r = iMux->Step(KMuxStep, err);
    if (r > 0) return 1;
    TInt e = iSink->Close();
    if (r < 0 || e != KErrNone) {
        LogF("vfetch: window join failed (%d): %s", e, err.c_str());
        StopWindowMux();
        Finish(r < 0 ? KErrCorrupt : e, _L("Cannot prepare the video"));
        return 0;
    }
    CloseJoin();
    iNextReady = ETrue;
    iNextStartMs = (TInt)iWin.startMs;
    iNextEndMs = (TInt)iWin.endMs;
    iNextLast = iWin.last;
    iPlayFrom = iWin.v0 + iWin.vn;
    if (iWaiting) DeliverWindow();
    return 0;
}

void CVideoFetch::StopWindowMux()
{
    iIdle->Cancel();
    if (!iMux && !iSink) return;
    TBool half = iSink != NULL;
    CloseJoin();
    if (half && iNextPath.Length()) iFs.Delete(iNextPath);
}

void CVideoFetch::DeliverWindow()
{
    iNextReady = EFalse;
    iWaiting = EFalse;
    iWinShown = ETrue;
    iCurEndMs = iNextEndMs;
    iLastSent = iNextLast;
    iPlayPosMs = iNextStartMs;
    TInt off = iOpenOffsetMs;
    iOpenOffsetMs = 0;
    LogF("vfetch: play window from %d (+%d)", iNextStartMs, off);
    TFileName path(iNextPath);
    iObs.FetchWindow(path, iNextStartMs, off, iTotalMs, iNextLast);
    SendStreamPiece();                  // may have waited for the player to catch up
}

void CVideoFetch::NextWindow()
{
    if (iState != EStream) return;
    if (iNextReady) { DeliverWindow(); return; }
    iWaiting = ETrue;
    LogF("vfetch: player waits at %d ms (have %d)", iCurEndMs, BufferedMs());
    ConsiderWindow();
    Progress();
    SendStreamPiece();
}

void CVideoFetch::SetPlayPos(TInt aMs)
{
    if (iState != EStream) return;
    iPlayPosMs = aMs;
    ConsiderWindow();
    SendStreamPiece();
}

void CVideoFetch::SeekStream(TInt aMs)
{
    if (iState != EStream) return;
    if (aMs < 0) aMs = 0;
    if (iTotalMs > 0 && aMs > iTotalMs - 1000) aMs = Max(0, iTotalMs - 1000);
    StopWindowMux();
    iNextReady = EFalse;
    iLastSent = EFalse;
    iWaiting = ETrue;
    iPlayPosMs = aMs;
    const yt::Mp4Track* v = iTr[0];
    TInt segStart = 0;
    if (v && !v->samples.empty() && v->samples[0].dts > 0) segStart = (TInt)yt::Mp4SampleMs(*v, 0);
    TBool near = v && !v->samples.empty() && aMs >= segStart &&
                 (iDl[0].iDone || (yt::U64)aMs < yt::Mp4EndMs(*v) + 20000);
    if (!near && (v || segStart > 0)) RestartAt(aMs);
    iSeekMs = aMs;
    LogF("vfetch: seek to %d ms%s", aMs, near ? " (arrived)" : "");
    ConsiderWindow();
    Progress();
    SendStreamPiece();
}

// Both downloads start again at the fragment that holds aMs (from 0 without an index), in a
// new pair of files that begin with the stream's head so core/mp4 reads them as before.
void CVideoFetch::RestartAt(TInt aMs)
{
    if (iTag) { iHub.CancelTag(*this, iTag); iTag = 0; }
    TFileName old[2];
    SegPath(0, old[0]);
    SegPath(1, old[1]);
    iSeg++;
    for (TInt k = 0; k < 2; k++) {
        TTrackDl& d = iDl[k];
        TInt from = 0, head = 0;
        if (iIx[k] && aMs > 0) {
            const yt::Mp4IndexRef& r = iIx[k]->refs[iIx[k]->Find((yt::U64)aMs)];
            from = (TInt)r.offset;
            head = (TInt)iIx[k]->headEnd;
        }
        TFileName np;
        SegPath(k, np);
        d.iFileLen = 0;
        if (from > 0 && head > 0) {      // copy the head (ftyp, moov, sidx) into the new file
            HBufC8* buf = HBufC8::New(head);
            RFile in, out;
            TInt err = buf ? in.Open(iFs, old[k], EFileRead | EFileShareAny) : KErrNoMemory;
            if (err == KErrNone) {
                TPtr8 p = buf->Des();
                err = in.Read(0, p, head);
                in.Close();
                if (err == KErrNone && p.Length() != head) err = KErrEof;
            }
            if (err == KErrNone) err = out.Replace(iFs, np, EFileWrite | EFileShareAny);
            if (err == KErrNone) { err = out.Write(*buf); out.Close(); }
            delete buf;
            if (err != KErrNone) { LogF("vfetch: restart head %d: %d", k, err); from = 0; }
            else d.iFileLen = head;
        }
        if (from == 0) d.iFileLen = 0;
        d.iSrcPos = from;
        d.iShift = from - d.iFileLen;
        d.iDone = EFalse;
        delete iTr[k];
        iTr[k] = NULL;
        iFs.Delete(old[k]);              // may still be open in the worker: then it stays till Cancel
    }
    iPlayFrom = 0;
    LogF("vfetch: restart at %d ms: video from byte %d, audio from %d", aMs, iDl[0].iSrcPos, iDl[1].iSrcPos);
}
