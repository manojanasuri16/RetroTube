// real_model_video: CRealModel's video side (watch, up next, quality, listen, download,
// comments, like / dislike, sleep timer). See real_model.h, vfetch.h, ui_video.h.
#include <badesca.h>
#include "real_model.h"
#include "ui_page.h"
#include "textconv.h"
#include "log.h"
#include "id3.h"
#include "ui_engine.h"

static const TInt KQualityCap = 720;
static const TInt EKeyVideosList = 0x7e01;  // list key of the downloaded videos page (beside real_model.cpp's keys)        // the quality picker offers up to this

static void ResetVideoItems(TAny* aPtr) { static_cast<RPointerArray<CUiItem>*>(aPtr)->ResetAndDestroy(); }

// ------------------------------------------------------------------ download observer glue
void TVideoDlObserver::FetchProgress(TInt aStage, TInt aPermille) { if (iModel) iModel->DlProgress(aStage, aPermille); }
void TVideoDlObserver::FetchDone(TInt aErr, const TDesC& aPath, const TDesC& aMsg)
{
    if (iModel) iModel->DlDone(aErr, aPath, aMsg);
}

// ------------------------------------------------------------------ watch
// a tap on a video: watch it, the videos after it in the same list are up next
// (a playlist page); elsewhere up next comes from its related videos.
void CRealModel::PlayVideoL(const RPointerArray<CUiItem>& aItems, TInt aIndex)
{
    TInt page = iHost ? iHost->HostPageType() : EPageList;
    TBool list = aItems.Count() > 1 && (page == EPageList || page == EPageDetail);
    RPointerArray<CUiItem> next;
    CleanupStack::PushL(TCleanupItem(ResetVideoItems, &next));
    if (list)
        for (TInt i = aIndex + 1; i < aItems.Count(); i++) {
            if (aItems[i]->iKind != EKindVideo) continue;
            CUiItem* c = aItems[i]->CloneL();
            if (next.Append(c) != KErrNone) { delete c; break; }
        }
    iVideoNext.ResetAndDestroy();
    iVideoNextList = next.Count() > 0;
    for (TInt i = 0; i < next.Count(); i++)
        if (iVideoNext.Append(next[i]) != KErrNone) delete next[i];
    next.Reset();
    CleanupStack::PopAndDestroy();
    WatchL(*aItems[aIndex], 0);
}

// from the background player: watch this one video (up next from its related videos);
// the sound-only player stays paused
void CRealModel::WatchOneL(const CUiItem& aItem, TInt aStartMs)
{
    if (yt::IsLocalId(tc::Str8(*aItem.iId))) { Toast(_L("This file has no video")); return; }
    iVideoNext.ResetAndDestroy();
    iVideoNextList = EFalse;
    WatchL(aItem, aStartMs);
    iVideoWasPlayingAudio = EFalse;
}

void CRealModel::WatchL(const CUiItem& aItem, TInt aStartMs)
{
    CUiItem* it = aItem.CloneL();
    delete iVideoItem;
    iVideoItem = it;
    iVideoResumeMs = aStartMs;
    if (!iVideo) {
        iVideo = CVideoScreen::NewL(*this);
        iVideo->SetPanel(iHost ? iHost->HostVideoPanel() : NULL);
    }
    // the audio player pauses while a video plays; the keys go to the video screen
    if (iPlayer->State() == EPlayPlaying || iPlayer->State() == EPlayLoading) {
        iVideoWasPlayingAudio = ETrue;
        iPlayer->Pause();
    }
    iPlayer->SetKeyTarget(iVideo);
    iVideo->SetVolumeStep(iSvc->Settings().iVolumeStep);
    iVideo->CloseVideo();
    iVideo->ShowL(*it->iTitle, it->iSub->Length() ? *it->iSub : *it->iArtist);
    TBuf<16> q;
    q.Format(_L("%dp"), iSvc->Settings().iVideoHeight);
    iVideo->SetQualityLabel(q);
    iVideo->SetProgress(_L("Getting the video"), 0);
    if (iWatch->Busy()) iWatch->Cancel();
    TInt err = iWatch->Start(*it->iId, iSvc->Settings().iVideoHeight, EFalse, aStartMs);
    LogF("watch: start %d", err);
    if (err != KErrNone) {
        TBuf<64> m;
        m.Format(_L("Could not start (%d)"), err);
        iVideo->SetMessage(m);
    }
    // up next: the related videos when the list gave none; also the like state
    if (!iSvc->Hub().Net().Offline()) {
        if (iNextReq) { iSvc->Cancel(iNextReq); iNextReq = 0; }
        iNextMode = ENextVideo;
        tc::ToUtf16(*it->iId, iNextFor);
        iNextReq = Max(0, iSvc->Next(*it->iId));
    }
    WatchInfoL(ETrue);
}

void CRealModel::SetVideoNextL(const yt::Vec<yt::Item>& aItems)
{
    if (!iVideoItem) return;
    if (iVideoNextList && iVideoNext.Count()) { LogF("up next: %d from the list", iVideoNext.Count()); return; }
    iVideoNextList = EFalse;
    iVideoNext.ResetAndDestroy();
    for (size_t i = 0; i < aItems.size(); i++) {
        if (aItems[i].kind != yt::KVideo || aItems[i].id.empty()) continue;
        if (tc::Ptr8(aItems[i].id) == *iVideoItem->iId) continue;
        CUiItem* c = ItemL(aItems[i]);
        if (!c) continue;
        if (iVideoNext.Append(c) != KErrNone) { delete c; break; }
    }
    LogF("up next: %d related", iVideoNext.Count());
}

void CRealModel::FetchProgress(TInt aStage, TInt aPermille)
{
    if (!iVideo || !iVideo->Shown()) return;
    TBuf<48> t;
    if (aStage == EFetchResolve) t.Copy(_L("Finding the stream"));
    else if (iWatch->Streaming()) t.Format(_L("Loading  %d%%"), Min(100, aPermille / 10));
    else if (aStage == EFetchJoin) t.Copy(_L("Joining picture and sound"));
    else {
        TInt h = iWatch->Height();
        t.Format(_L("Downloading %dp  %d%%"), h, Min(100, aPermille / 10));
    }
    iVideo->SetProgress(t, aPermille);
}

void CRealModel::FetchDone(TInt aErr, const TDesC& aPath, const TDesC& aMsg)
{
    LogF("watch: done %d", aErr);
    if (!iVideo || !iVideo->Shown()) return;
    if (aErr != KErrNone) {
        iVideo->SetMessage(aMsg.Length() ? aMsg : (const TDesC&)_L("Could not get this video"));
        return;
    }
    TBuf<16> q;
    q.Format(_L("%dp"), iWatch->Height() ? iWatch->Height() : iSvc->Settings().iVideoHeight);
    iVideo->SetQualityLabel(q);
    iVideo->SetWindow(0, 0, ETrue, EFalse);         // a whole file on the card
    TRAPD(err, iVideo->OpenL(aPath, iVideoResumeMs));
    if (err != KErrNone) {
        TBuf<64> m;
        m.Format(_L("The phone cannot open the video (%d)"), err);
        iVideo->SetMessage(m);
    }
}

// streaming: a window of the video is ready (the first, the next, or after a seek)
void CRealModel::FetchWindow(const TDesC& aPath, TInt aStartMs, TInt aOffsetMs, TInt aTotalMs, TBool aLast)
{
    if (!iVideo || !iVideo->Shown()) return;
    TBuf<16> q;
    q.Format(_L("%dp"), iWatch->Height() ? iWatch->Height() : iSvc->Settings().iVideoHeight);
    iVideo->SetQualityLabel(q);
    iVideo->SetWindow(aStartMs, aTotalMs, aLast, ETrue);
    TRAPD(err, iVideo->OpenL(aPath, aOffsetMs));
    if (err != KErrNone) {
        TBuf<64> m;
        m.Format(_L("The phone cannot open the video (%d)"), err);
        iVideo->SetMessage(m);
    }
}

void CRealModel::VideoWindowEnded()
{
    if (iWatch->Streaming()) { iWatch->NextWindow(); return; }
    // the download stopped with an error while this piece played: say so; a seek starts it again
    if (iVideo && iVideo->Shown()) iVideo->SetMessage(_L("The video stopped loading. Drag the bar to try again"));
}

void CRealModel::VideoSeek(TInt aMs)
{
    if (iWatch->Streaming()) { iWatch->SeekStream(aMs); return; }
    // the stream stopped (an error): start the video again from there
    if (iVideoItem) TRAP_IGNORE(WatchL(*iVideoItem, aMs));
}

void CRealModel::VideoPosition(TInt aMs) { iWatch->SetPlayPos(aMs); }

// ------------------------------------------------------------------ the screen's buttons
void CRealModel::LeaveVideo()
{
    if (iVideo) iVideo->Hide();             // first: the player lets go of the window file
    iCommentsOpen = EFalse;
    if (iHost) iHost->HostWatch(NULL);
    if (iWatch->Busy()) iWatch->Cancel();
    if (iNextReq && iNextMode == ENextVideo) { iSvc->Cancel(iNextReq); iNextReq = 0; }
    iPlayer->SetKeyTarget(NULL);
    iPlayer->StartVolumeKeys();         // the audio player's target again
    // backed out before the video started: the music goes on
    if (iVideoWasPlayingAudio) { iVideoWasPlayingAudio = EFalse; iPlayer->Resume(); }
    Notify(EChgPlayer);
}

void CRealModel::VideoBack()
{
    if (iCommentsOpen && CommentsForVideo()) { CloseComments(); return; }   // back from the comments first
    LeaveVideo();
}

TBool CRealModel::CommentsForVideo() const
{
    return iVideoItem && iCommentsFor && *iCommentsFor == *iVideoItem->iId;
}

void CRealModel::ShowCommentsL()
{
    if (!iVideoItem) return;
    iCommentsOpen = ETrue;
    if (!CommentsForVideo() || iCommentsState == ELoadError || iCommentsState == ELoadNone) {
        // (again) from YouTube: a new video, or the last try failed
        if (iCommentsReq) { iSvc->Cancel(iCommentsReq); iCommentsReq = 0; }
        iComments.ResetAndDestroy();
        HBufC8* id = iVideoItem->iId->AllocL();
        delete iCommentsFor;
        iCommentsFor = id;
        delete iCommentsMsg;
        iCommentsMsg = NULL;
        TInt r = iSvc->Comments(*id);
        if (r < 0) {
            iCommentsState = ELoadError;
            iCommentsMsg = _L("Could not reach YouTube").AllocL();
        } else {
            iCommentsReq = r;
            iCommentsState = ELoadBusy;
        }
        LogF("comments: open, request %d", r);
    }
    WatchInfoL(EFalse);
}

void CRealModel::CloseComments()
{
    iCommentsOpen = EFalse;
    WatchInfo();
}

void CRealModel::CommentsReadyL(const yt::Page& aPage)
{
    iComments.ResetAndDestroy();
    for (size_t s = 0; s < aPage.shelves.size(); s++)
        for (size_t i = 0; i < aPage.shelves[s].items.size(); i++) {
            CUiItem* it = ItemL(aPage.shelves[s].items[i], NULL);
            if (!it) continue;
            CleanupStack::PushL(it);
            iComments.AppendL(it);
            CleanupStack::Pop(it);
        }
    delete iCommentsMsg;
    iCommentsMsg = NULL;
    if (!aPage.sub.empty()) iCommentsMsg = UiFromUtf8L(tc::Ptr8(aPage.sub));
    iCommentsState = ELoadOk;
    LogF("comments: %d shown", iComments.Count());
}

void CRealModel::VideoStarted()
{
    TInt err = iPlayer->StartVolumeKeys();      // re-register: the phone's player may have taken the keys
    LogF("video: playing, volume keys %d", err);
    iVideoWasPlayingAudio = EFalse;             // the user chose the video
}

void CRealModel::VideoVolume(TInt aStep)
{
    CSettings& st = iSvc->Settings();
    if (st.iVolumeStep != aStep) { st.iVolumeStep = aStep; st.Save(); }
    iPlayer->SetVolume(aStep);
}

void CRealModel::VideoError(TInt aErr) { LogF("video: error %d", aErr); }

void CRealModel::VideoEnded()
{
    if (iSleepAtEnd) {
        iSleepAtEnd = EFalse;
        iPlayer->SetSleepAtEnd(EFalse);
        if (iVideo) iVideo->SetMessage(_L("Sleep timer: stopped"));
        return;
    }
    if (iSvc->Settings().iAutoplay && iVideoNext.Count()) VideoNext();
}

void CRealModel::VideoNext()
{
    if (!iVideoNext.Count()) {
        if (iVideo) iVideo->SetMessage(_L("Nothing up next yet"));
        return;
    }
    CUiItem* n = iVideoNext[0];
    iVideoNext.Remove(0);
    CleanupStack::PushL(n);
    // the rest of a list stays up next; related videos are fetched again for the new one
    if (!iVideoNextList) iVideoNext.ResetAndDestroy();
    TRAPD(err, WatchL(*n, 0));
    CleanupStack::PopAndDestroy(n);
    if (err != KErrNone) LogF("video next: %d", err);
}

void CRealModel::VideoMenu() { TRAP_IGNORE(VideoMenuL()); }

void CRealModel::VideoMenuL()
{
    if (!iVideoItem) return;
    CUiItem* it = iVideoItem->CloneL();      // WatchL may replace iVideoItem
    CleanupStack::PushL(it);
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(8);
    CleanupStack::PushL(o);
    enum { EQ = 0, EListen, EDl, ELike, EDislike, EComments, EChannel, ESleep, ECount };
    TInt map[ECount];
    TInt n = 0;
    TBuf<40> q;
    q.Format(_L("Quality (%dp)"), iWatch->Height() ? iWatch->Height() : iSvc->Settings().iVideoHeight);
    o->AppendL(q); map[n++] = EQ;
    o->AppendL(_L("Play in the background (sound only)")); map[n++] = EListen;
    o->AppendL(VideoSaved(*it) ? _L("Downloaded") : _L("Download video")); map[n++] = EDl;
    if (iSvc->SignedIn()) {
        TBool same = tc::Ptr8(iSvc->iLastWatch) == *it->iId;
        TInt st = same ? iSvc->iLastLikeStatus : 0;
        o->AppendL(st == 1 ? _L("Remove like") : _L("Like")); map[n++] = ELike;
        o->AppendL(st == -1 ? _L("Remove dislike") : _L("Dislike")); map[n++] = EDislike;
    }
    o->AppendL(_L("Comments")); map[n++] = EComments;
    o->AppendL(_L("Sleep timer")); map[n++] = ESleep;
    TInt k = Choose(*it->iTitle, *o);
    CleanupStack::PopAndDestroy(o);
    if (k >= 0 && k < n) {
        switch (map[k]) {
        case EQ: QualityMenuL(); break;
        case EListen: ListenL(*it); break;
        case EDl: if (!VideoSaved(*it)) DownloadVideo(*it); break;
        case ELike: {
            TBool same = tc::Ptr8(iSvc->iLastWatch) == *it->iId;
            RateVideo(*it, same && iSvc->iLastLikeStatus == 1 ? 0 : 1);
            break; }
        case EDislike: {
            TBool same = tc::Ptr8(iSvc->iLastWatch) == *it->iId;
            RateVideo(*it, same && iSvc->iLastLikeStatus == -1 ? 0 : -1);
            break; }
        case EComments: OpenCommentsL(*it); break;
        case ESleep: SleepMenuL(); break;
        default: break;
        }
    }
    CleanupStack::PopAndDestroy(it);
}

void CRealModel::QualityMenuL()
{
    const RArray<TInt>& qs = iWatch->Qualities();
    RArray<TInt> hs;
    CleanupClosePushL(hs);
    for (TInt i = 0; i < qs.Count(); i++) if (qs[i] <= KQualityCap) hs.AppendL(qs[i]);
    if (!hs.Count()) { static const TInt KDef[] = { 144, 240, 360, 480, 720 }; for (TInt i = 0; i < 5; i++) hs.AppendL(KDef[i]); }
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(6);
    CleanupStack::PushL(o);
    for (TInt i = 0; i < hs.Count(); i++) {
        TBuf<24> t;
        t.Format(_L("%dp"), hs[i]);
        if (hs[i] == 360) t.Append(_L(" (default)"));
        o->AppendL(t);
    }
    TInt k = Choose(_L("Video quality"), *o);
    CleanupStack::PopAndDestroy(o);
    if (k >= 0 && k < hs.Count()) {
        CSettings& st = iSvc->Settings();
        st.iVideoHeight = hs[k];
        st.Save();
        LogF("quality: %dp", hs[k]);
        if (iVideoItem && iVideo && iVideo->Shown()) {
            TInt pos = iVideo->HasVideo() ? iVideo->PositionMs() : 0;
            CUiItem* it = iVideoItem->CloneL();
            CleanupStack::PushL(it);
            WatchL(*it, pos);
            CleanupStack::PopAndDestroy(it);
        }
    }
    CleanupStack::PopAndDestroy(&hs);
}

// the video as sound only through the audio player (HLS, keeps playing in the background)
void CRealModel::ListenL(const CUiItem& aItem)
{
    CUiItem* c = aItem.CloneL();
    CleanupStack::PushL(c);
    iVideoWasPlayingAudio = EFalse;
    LeaveVideo();
    PlayRadioL(*c);
    CleanupStack::PopAndDestroy(c);
    Toast(_L("Playing in the background"));
}

void CRealModel::RateVideo(const CUiItem& aItem, TInt aRating)
{
    iSvc->Rate(*aItem.iId, aRating > 0 ? ERateLike : aRating < 0 ? ERateDislike : ERateNone);
    if (tc::Ptr8(iSvc->iLastWatch) == *aItem.iId) iSvc->iLastLikeStatus = aRating;
    const TDesC& t = aRating > 0 ? _L("Liked") : aRating < 0 ? _L("Disliked") : _L("Rating removed");
    if (iVideo && iVideo->Shown()) { iVideo->SetMessage(t); WatchInfo(); }
    else Toast(t);
}

void CRealModel::OpenCommentsL(const CUiItem& aItem)
{
    if (!iHost) return;
    // the video on screen: its comments open under it and it plays on, like the app
    if (iVideo && iVideo->Shown() && iVideoItem && *iVideoItem->iId == *aItem.iId) {
        ShowCommentsL();
        return;
    }
    yt::Str id("CM:");
    id += tc::Str8(*aItem.iId);
    CUiItem* c = CUiItem::NewL(EKindPlaylist, id.c_str(), "Comments", NULL, NULL, NULL, NULL, 0);
    CleanupStack::PushL(c);
    if (iVideo && iVideo->Shown()) {
        if (iVideo->Playing()) iVideo->Pause();
        LeaveVideo();
    }
    iHost->HostOpenL(EPageDetail, c);
    CleanupStack::PopAndDestroy(c);
}

// ------------------------------------------------------------------ item menu (lists)
void CRealModel::VideoItemMenuL(const CUiItem& aIt)
{
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(8);
    CleanupStack::PushL(o);
    enum { EWatch = 0, EListen, EDl, EComments, EPlaylist };
    o->AppendL(_L("Watch"));
    o->AppendL(_L("Play in the background"));
    o->AppendL(VideoSaved(aIt) ? _L("Downloaded") : _L("Download video"));
    o->AppendL(_L("Comments"));
    o->AppendL(_L("Add to playlist..."));
    TInt i = Choose(*aIt.iTitle, *o);
    CleanupStack::PopAndDestroy(o);
    switch (i) {
    case EWatch: {
        RPointerArray<CUiItem> one;
        CleanupClosePushL(one);
        one.AppendL(const_cast<CUiItem*>(&aIt));
        PlayVideoL(one, 0);
        CleanupStack::PopAndDestroy(&one);
        break; }
    case EListen: PlayRadioL(aIt); break;
    case EDl: if (!VideoSaved(aIt)) DownloadVideo(aIt); break;
    case EComments: OpenCommentsL(aIt); break;
    case EPlaylist: AddToPlaylistL(aIt); break;
    default: break;
    }
    SyncPlayer(EFalse);
}

// ------------------------------------------------------------------ downloads (F:\YT\)
TBool CRealModel::VideoSaved(const CUiItem& aItem)
{
    TFileName dir, p;
    CVideoFetch::YtDir(iFs, dir);
    TBuf<16> id;
    id.Copy(aItem.iId->Left(16));
    // any height in the YT folder itself (not the cache)
    static const TInt KH[] = { 1080, 720, 480, 360, 240, 144 };
    for (TUint i = 0; i < sizeof(KH) / sizeof(KH[0]); i++) {
        p = dir;
        p.Append(id);
        p.AppendFormat(_L("_%dp.mp4"), KH[i]);
        TEntry e;
        if (iFs.Entry(p, e) == KErrNone && e.iSize > 0) return ETrue;
    }
    return EFalse;
}

void CRealModel::DownloadVideo(const CUiItem& aItem)
{
    for (TInt i = 0; i < iDlQueue.Count(); i++)
        if (*iDlQueue[i]->iId == *aItem.iId) { Toast(_L("Already waiting to download")); return; }
    if (iDl->Busy() && iDl->VideoId() == *aItem.iId) { Toast(_L("Already downloading")); return; }
    CUiItem* c = NULL;
    TRAPD(err, c = aItem.CloneL());
    if (err != KErrNone || iDlQueue.Append(c) != KErrNone) { delete c; return; }
    TFileName dir;
    CVideoFetch::YtDir(iFs, dir);
    TBuf<80> t;
    if (iDl->Busy()) t.Format(_L("Download queued (%d waiting)"), iDlQueue.Count());
    else t.Format(_L("Downloading to %S"), &dir);
    Toast(t);
    StartNextDownload();
}

void CRealModel::StartNextDownload()
{
    while (!iDl->Busy() && iDlQueue.Count()) {
        CUiItem* it = iDlQueue[0];
        TInt err = iDl->Start(*it->iId, iSvc->Settings().iVideoHeight, ETrue);
        LogF("download: start %d", err);
        if (err == KErrNone) return;
        iDlQueue.Remove(0);
        delete it;
    }
}

void CRealModel::DlProgress(TInt /*aStage*/, TInt /*aPermille*/) {}

void CRealModel::DlDone(TInt aErr, const TDesC& aPath, const TDesC& aMsg)
{
    CUiItem* it = iDlQueue.Count() ? iDlQueue[0] : NULL;
    if (it) iDlQueue.Remove(0);
    TBuf<200> t;
    if (aErr == KErrNone) {
        t.Copy(_L("Saved "));
        t.Append(aPath.Left(120));
    } else {
        t.Copy(_L("Download failed: "));
        t.Append(aMsg.Left(100));
    }
    LogF("download: done %d", aErr);
    if (aErr == KErrNone && it) TRAP_IGNORE(NoteDownloadL(*it));
    if (iVideo && iVideo->Shown()) { iVideo->SetMessage(t); WatchInfo(); }
    else Toast(t);
    delete it;
    StartNextDownload();
}

// ------------------------------------------------------------------ sleep timer (once a second)
void CRealModel::VideoSleepTick()
{
    if (!iVideo || !iVideo->Playing() || iSleepEnd.Int64() == 0) return;
    TTime now;
    now.HomeTime();
    if (now < iSleepEnd) return;
    iSleepEnd = TTime(0);
    iPlayer->SetSleepMinutes(0);
    iVideo->Pause();
    iVideo->SetMessage(_L("Sleep timer: paused"));
    LogLine("sleep: video paused");
}

// ------------------------------------------------------------------ downloaded videos list
// <YT folder>videos.txt: one "id<TAB>title<TAB>channel line" per download (UTF-8), so the
// list has titles; a line whose file is gone is skipped.
_LIT(KVideoIndex, "videos.txt");

void CRealModel::NoteDownloadL(const CUiItem& aItem)
{
    TFileName p;
    CVideoFetch::YtDir(iFs, p);
    p.Append(KVideoIndex);
    yt::Str line = tc::Str8(*aItem.iId);
    line += '\t';
    line += aItem.iRawTitle ? tc::Str8(*aItem.iRawTitle) : tc::ToUtf8(*aItem.iTitle);
    line += '\t';
    line += tc::ToUtf8(aItem.iSub->Length() ? *aItem.iSub : *aItem.iArtist);
    line += "\r\n";
    for (size_t i = 0; i + 2 < line.size(); i++) if (line[i] == '\r' || line[i] == '\n') line[i] = ' ';
    RFile f;
    TInt err = f.Open(iFs, p, EFileWrite | EFileShareAny);
    if (err == KErrNotFound) err = f.Create(iFs, p, EFileWrite | EFileShareAny);
    User::LeaveIfError(err);
    CleanupClosePushL(f);
    TInt pos = 0;
    f.Seek(ESeekEnd, pos);
    User::LeaveIfError(f.Write(tc::Ptr8(line)));
    CleanupStack::PopAndDestroy(&f);
}

void CRealModel::VideosListL()
{
    TFileName p;
    CVideoFetch::YtDir(iFs, p);
    p.Append(KVideoIndex);
    RPointerArray<CUiItem> items;
    CleanupStack::PushL(TCleanupItem(ResetVideoItems, &items));
    RFile f;
    if (f.Open(iFs, p, EFileRead | EFileShareReadersOnly) == KErrNone) {
        CleanupClosePushL(f);
        TInt size = 0;
        f.Size(size);
        HBufC8* buf = HBufC8::NewLC(Min(size, 0x80000));
        TPtr8 b = buf->Des();
        User::LeaveIfError(f.Read(b));
        yt::Str all = tc::Str8(b);
        CleanupStack::PopAndDestroy(buf);
        CleanupStack::PopAndDestroy(&f);
        // newest first, each id once
        size_t end = all.size();
        while (end > 0) {
            size_t start = end;
            while (start > 0 && all[start - 1] != '\n') start--;
            yt::Str ln = all.substr(start, end - start);
            end = start > 0 ? start - 1 : 0;
            while (!ln.empty() && (ln[ln.size() - 1] == '\r' || ln[ln.size() - 1] == '\n')) ln = ln.substr(0, ln.size() - 1);
            size_t t1 = ln.find('\t');
            if (t1 == yt::Str::npos || t1 == 0) continue;
            size_t t2 = ln.find('\t', t1 + 1);
            yt::Str id = ln.substr(0, t1);
            yt::Str title = ln.substr(t1 + 1, t2 == yt::Str::npos ? yt::Str::npos : t2 - t1 - 1);
            yt::Str sub = t2 == yt::Str::npos ? yt::Str() : ln.substr(t2 + 1);
            TBool dup = EFalse;
            for (TInt i = 0; i < items.Count() && !dup; i++) if (*items[i]->iId == tc::Ptr8(id)) dup = ETrue;
            if (dup) continue;
            yt::Str thumb = yt::VideoThumb(id);
            CUiItem* it = CUiItem::NewL(EKindVideo, id.c_str(), title.c_str(), sub.c_str(), NULL, sub.c_str(),
                                        thumb.c_str(), 0);
            if (!VideoSaved(*it)) { delete it; continue; }
            if (items.Append(it) != KErrNone) { delete it; break; }
        }
    }
    if (iHost) iHost->HostListL(_L("Downloaded videos"),
                                _L("No downloaded videos yet. Open a video, tap the three dots, then Download video."),
                                items, EKeyVideosList, EFalse);
    CleanupStack::PopAndDestroy();
}

// ------------------------------------------------------------------ the list under the video
void CRealModel::SetHost(MUiHost* aHost)
{
    iHost = aHost;
    if (iVideo) iVideo->SetPanel(aHost ? aHost->HostVideoPanel() : NULL);
}

static void SetFromUtf8L(HBufC*& aDst, const yt::Str& aText)
{
    HBufC* b = UiFromUtf8L(tc::Ptr8(aText));
    delete aDst;
    aDst = b;
}

void CRealModel::WatchInfoL(TBool aNewVideo)
{
    if (!iVideoItem || !iHost) return;
    if (!iWatchInfo) iWatchInfo = new (ELeave) CUiWatchInfo;
    CUiWatchInfo& w = *iWatchInfo;
    if (aNewVideo || !w.iItem || *w.iItem->iId != *iVideoItem->iId) w.ResetL(*iVideoItem);
    w.iNext = &iVideoNext;
    w.iSaved = VideoSaved(*iVideoItem);
    w.iSignedIn = iSvc->SignedIn();
    w.iAutoplay = iSvc->Settings().iAutoplay;
    w.iNextLoading = iNextReq != 0 && iNextMode == ENextVideo;
    TBool cm = CommentsForVideo();
    if (!cm) iCommentsOpen = EFalse;            // another video: its own comments, when asked
    w.iComments = iCommentsOpen;
    w.iCommentsState = cm ? iCommentsState : ELoadNone;
    w.iCommentList = &iComments;
    CUiWatchInfo::SetL(w.iCommentsMsg, cm && iCommentsMsg ? TPtrC(*iCommentsMsg) : TPtrC(KNullDesC));
    if (tc::Ptr8(iSvc->iLastWatch) == *iVideoItem->iId) {
        // the watch page answered: views, age, channel, likes, description
        SetFromUtf8L(w.iViews, iSvc->iLastViews);
        SetFromUtf8L(w.iAge, iSvc->iLastAge);
        if (!iSvc->iLastChannel.empty()) SetFromUtf8L(w.iChannel, iSvc->iLastChannel);
        SetFromUtf8L(w.iSubs, iSvc->iLastSubs);
        SetFromUtf8L(w.iLikes, iSvc->iLastLikes);
        SetFromUtf8L(w.iDesc, iSvc->iLastDesc);
        if (!iSvc->iLastChannelThumb.empty()) CUiWatchInfo::Set8L(w.iAvatar, tc::Ptr8(iSvc->iLastChannelThumb));
        CUiWatchInfo::Set8L(w.iChannelId, tc::Ptr8(iSvc->iLastChannelId));
        w.iLike = iSvc->iLastLikeStatus;
        w.iSubscribed = w.iSignedIn ? iSvc->iLastSubscribed : -1;
        w.iLoaded = ETrue;
    }
    iHost->HostWatch(&w);
}

void CRealModel::WatchBtnL(TInt aBtn)
{
    if (!iVideoItem) return;
    CUiItem* it = iVideoItem->CloneL();      // WatchL / LeaveVideo may replace iVideoItem
    CleanupStack::PushL(it);
    TBool same = tc::Ptr8(iSvc->iLastWatch) == *it->iId;
    switch (aBtn) {
    case EWBLike:
    case EWBDislike: {
        if (!iSvc->SignedIn()) { Toast(_L("Sign in to rate videos: tap You, then Sign in")); break; }
        TInt want = aBtn == EWBLike ? 1 : -1;
        RateVideo(*it, same && iSvc->iLastLikeStatus == want ? 0 : want);
        break; }
    case EWBSubscribe: {
        if (!iSvc->SignedIn()) { Toast(_L("Sign in to subscribe: tap You, then Sign in")); break; }
        if (!same || iSvc->iLastChannelId.empty()) { Toast(_L("The channel is still loading")); break; }
        TBool on = iSvc->iLastSubscribed != 1;
        TInt r = iSvc->Subscribe(tc::Ptr8(iSvc->iLastChannelId), on);
        if (r < 0) { Toast(_L("Could not reach YouTube")); break; }
        iSvc->iLastSubscribed = on ? 1 : 0;      // at once; put back if YouTube says no
        Toast(on ? _L("Subscribed") : _L("Unsubscribed"));
        WatchInfoL(EFalse);
        break; }
    case EWBChannel: {
        if (!same || iSvc->iLastChannelId.empty()) { Toast(_L("The channel is still loading")); break; }
        CUiItem* c = CUiItem::NewL(EKindArtist, iSvc->iLastChannelId.c_str(), iSvc->iLastChannel.c_str(),
                                   NULL, NULL, iSvc->iLastSubs.c_str(),
                                   iSvc->iLastChannelThumb.empty() ? NULL : iSvc->iLastChannelThumb.c_str(), 0);
        CleanupStack::PushL(c);
        if (iVideo && iVideo->Shown() && iVideo->Playing()) iVideo->Pause();
        LeaveVideo();
        if (iHost) iHost->HostOpenL(EPageDetail, c);
        CleanupStack::PopAndDestroy(c);
        break; }
    case EWBDownload:
        if (VideoSaved(*it)) Toast(_L("Already on the phone: You tab, Downloads"));
        else DownloadVideo(*it);
        break;
    case EWBListen: ListenL(*it); break;
    case EWBSave: AddToPlaylistL(*it); break;
    case EWBQuality: QualityMenuL(); break;
    case EWBComments: OpenCommentsL(*it); break;
    case EWBCommentsClose: CloseComments(); break;
    case EWBSleep: SleepMenuL(); break;
    case EWBAutoplay: {
        TBool on = !iSvc->Settings().iAutoplay;
        SetSetting(ESetAutoplay, on);
        Toast(on ? _L("Autoplay on") : _L("Autoplay off"));
        WatchInfoL(EFalse);
        break; }
    default: break;
    }
    CleanupStack::PopAndDestroy(it);
}

// a tap on an up next card: watch it; in a list, the videos after it stay up next
void CRealModel::WatchOpenL(TInt aK)
{
    if (aK < 0 || aK >= iVideoNext.Count()) return;
    CUiItem* n = iVideoNext[aK];
    iVideoNext.Remove(aK);
    CleanupStack::PushL(n);
    if (iVideoNextList)
        for (TInt i = 0; i < aK; i++) { delete iVideoNext[0]; iVideoNext.Remove(0); }
    else iVideoNext.ResetAndDestroy();       // its own related videos come next
    WatchL(*n, 0);
    CleanupStack::PopAndDestroy(n);
}

void CRealModel::SubscribeDone(TBool aOk)
{
    if (aOk) return;
    // YouTube said no: show the button as it was
    if (iSvc->iLastSubscribed >= 0) iSvc->iLastSubscribed = 1 - iSvc->iLastSubscribed;
    Toast(_L("The subscription was not saved on the account"));
    WatchInfo();
}
