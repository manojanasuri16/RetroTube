#include "service.h"
#include "vconv.h"
#include "auth.h"
#include "textconv.h"
#include "log.h"

_LIT(KCookieDirNote, "No sign-in cookie in E:\\Data\\RetroTube\\cookie.txt");

// ------------------------------------------------------------------ setup
CService* CService::NewL(RFs& aFs, const TDesC& aDataDir, MServiceObserver& aObs, const TDesC8& aVersion)
{
    CService* s = new (ELeave) CService(aFs, aObs);
    CleanupStack::PushL(s);
    s->ConstructL(aDataDir, aVersion);
    CleanupStack::Pop();
    return s;
}

void CService::ConstructL(const TDesC& aDataDir, const TDesC8& aVersion)
{
    iDataDir.Copy(aDataDir);
    if (iDataDir.Length() == 0 || iDataDir[iDataDir.Length() - 1] != '\\') iDataDir.Append('\\');
    TInt e = iFs.MkDirAll(iDataDir);
    LogF("boot: service data dir %d", e);
    iErrCb = new (ELeave) CAsyncCallBack(TCallBack(ErrCb, this), CActive::EPriorityStandard);
    LogLine("boot: service net hub");
    iHub = CNetHub::NewL();
    LogLine("boot: service settings");
    iSettings = CSettings::NewL(iFs, iDataDir);
    iHub->Net().SetIap(iSettings->iIap);
    LogLine("boot: service session");
    iSession = CYtSession::NewL(*iHub, *iSettings);
    LogLine("boot: service stream adapters");
    iStreams = CStreamAdapter::NewL(*iHub, *iSession);
    iSegments = CSegmentAdapter::NewL(*iHub, *iStreams);
    LogLine("boot: service library");
    iLibrary = CLibrary::NewL(iFs, iDataDir);
    // optional parts: a failure is logged and the app runs without them
    LogLine("boot: service localscan");
    TFileName p(iDataDir);
    p.Append(_L("localindex.txt"));
    TRAP(e, iLocal = CLocalScan::NewL(iFs, p, this));
    if (e != KErrNone) { LogF("boot: service localscan failed %d", e); iLocal = NULL; }
    else {
        LogLine("boot: service localscan index");
        TInt r = iLocal->LoadIndex();
        LogF("boot: service localscan index %d, %d songs", r, iLocal->Count());
    }
    LogLine("boot: service thumbs");
    p.Copy(iDataDir);
    p.Append(_L("thumbs\\"));
    TRAP(e, iThumbs = CThumbs::NewL(*iHub, iFs, p, *this));
    if (e != KErrNone) { LogF("boot: service thumbs failed %d", e); iThumbs = NULL; }
    LogLine("boot: service scrobbler");
    TRAP(e, iScrobbler = CScrobbler::NewL(*iHub, iFs, *iSettings, iDataDir, aVersion));
    if (e != KErrNone) { LogF("boot: service scrobbler failed %d", e); iScrobbler = NULL; }
    LogLine("boot: service ready");
}

CService::~CService()
{
    delete iErrCb;
    delete iScrobbler;
    delete iThumbs;
    delete iLocal;
    delete iLibrary;
    delete iSegments;
    delete iStreams;
    if (iSession) iSession->Forget(*this);
    delete iSession;
    delete iHub;
    delete iSettings;
    iJobs.ResetAndDestroy();
}

void CService::ApplySettings() { iHub->Net().SetIap(iSettings->iIap); }
void CService::RescanLocal() { if (!iLocal) return; TRAPD(e, iLocal->StartL(iSettings->iMusicDirs)); if (e != KErrNone) LogF("rescan failed %d", e); }
void CService::ThumbReady(const TDesC8& aUrl) { if (iThumbObs) iThumbObs->ThumbReady(aUrl); }
void CService::ThumbFailed(const TDesC8& aUrl) { if (iThumbObs) iThumbObs->ThumbFailed(aUrl); }
void CService::ThumbDropped(const TDesC8& aUrl) { if (iThumbObs) iThumbObs->ThumbDropped(aUrl); }

// ------------------------------------------------------------------ helpers
void CService::ToQItem(const yt::Item& aItem, TQItem& aOut)
{
    aOut = TQItem();
    tc::ToUtf16(aItem.id, aOut.iId);
    tc::ToUtf16(aItem.title, aOut.iTitle);
    tc::ToUtf16(aItem.artist.empty() ? aItem.sub : aItem.artist, aOut.iArtist);
    if (aItem.thumb.size() <= (size_t)aOut.iThumb.MaxLength()) aOut.iThumb.Copy(tc::Ptr8(aItem.thumb));
    aOut.iDurSecs = aItem.durSecs;
    aOut.iKind = aItem.kind == yt::KVideo ? EQVideo : EQSong;
}

void CService::FromQItem(const TQItem& aItem, yt::Item& aOut)
{
    aOut = yt::Item();
    aOut.kind = aItem.iKind == EQVideo ? yt::KVideo : yt::KSong;
    tc::ToUtf8(aItem.iId, aOut.id);
    tc::ToUtf8(aItem.iTitle, aOut.title);
    tc::ToUtf8(aItem.iArtist, aOut.artist);
    aOut.sub = aOut.artist;
    aOut.thumb = tc::Str8(aItem.iThumb);
    aOut.durSecs = aItem.iDurSecs;
}

void CService::ErrText(TInt aErr, TInt aHttp, TDes& aOut)
{
    switch (aErr) {
    case -1: aOut = _L("Bad address"); break;
    case -2: aOut = _L("Cannot find the server"); break;
    case -3: aOut = _L("Cannot connect"); break;
    case -4: aOut = _L("Secure connection failed"); break;
    case -5: aOut.Format(_L("Server answered HTTP %d"), aHttp); break;
    case -12: aOut = _L("Timed out"); break;
    case -14: aOut = _L("No network connection"); break;
    default: aOut.Format(_L("Network error %d"), aErr); break;
    }
}

TInt CService::SlotOf(TInt aKind)
{
    switch (aKind) {
    case EReqHomeMore: return EReqHome;
    case EReqSearchMore: return EReqSearch;
    case EReqRate: case EReqPlaylistAdd: case EReqPlaylistCreate: case EReqSubscribe: return 0;   // mutations never supersede
    default: return aKind;
    }
}

CService::TJob* CService::NewJob(TInt aKind)
{
    TJob* j = new TJob;
    if (j) { j->iKind = aKind; }
    return j;
}

CService::TJob* CService::FindJob(TInt aReq)
{
    for (TInt i = 0; i < iJobs.Count(); i++) if (iJobs[i]->iReq == aReq) return iJobs[i];
    return NULL;
}

void CService::Drop(TJob* aJob)
{
    for (TInt p = 0; p < 4; p++) iHub->CancelTag(*this, aJob->iReq * 4 + p);
    for (TInt i = 0; i < iJobs.Count(); i++) if (iJobs[i] == aJob) { iJobs.Remove(i); break; }
    delete aJob;
}

void CService::Cancel(TInt aReq)
{
    TJob* j = FindJob(aReq);
    if (j) Drop(j);
}

void CService::CancelAll()
{
    while (iJobs.Count()) Drop(iJobs[0]);
}

// takes ownership; returns the request id or a negative error
TInt CService::Submit(TJob* aJob, TBool aSlot)
{
    if (!aJob) return KErrNoMemory;
    TInt slot = SlotOf(aJob->iKind);
    if (aSlot && slot) {
        for (TInt i = iJobs.Count() - 1; i >= 0; i--)
            if (SlotOf(iJobs[i]->iKind) == slot) Drop(iJobs[i]);
    }
    aJob->iReq = iNextReq++;
    if (iJobs.Append(aJob) != KErrNone) { delete aJob; return KErrNoMemory; }
    TInt req = aJob->iReq;           // Ensure() can fail and delete the job synchronously
    if (aJob->iStage == -1) { if (!iErrCb->IsActive()) iErrCb->CallBack(); return req; }
    iSession->Ensure(*this);
    return req;
}

// async error delivery for requests refused up front
TInt CService::ErrCb(TAny* aPtr)
{
    CService* s = (CService*)aPtr;
    for (TInt i = 0; i < s->iJobs.Count(); i++) {
        TJob* j = s->iJobs[i];
        if (j->iStage != -1) continue;
        s->iJobs.Remove(i);
        TBuf<96> m;
        tc::ToUtf16(j->iErr, m);
        TInt req = j->iReq; TInt kind = j->iKind;
        delete j;
        s->iObs.ServiceError(req, (TReqKind)kind, m);
        i = -1;
    }
    return 0;
}

#define NEWJOB(kind) TJob* j = NewJob(kind); if (!j) return KErrNoMemory

TInt CService::EnsureSession() { NEWJOB(EReqSession); return Submit(j); }

TInt CService::Home(const TDesC8& aChip)
{
    NEWJOB(EReqHome);
    j->iA = tc::Str8(aChip);
    return Submit(j);
}

TInt CService::HomeMore(const yt::Str& aCont)
{
    NEWJOB(EReqHomeMore);
    j->iA = aCont;
    return Submit(j);
}

TInt CService::Explore() { NEWJOB(EReqExplore); return Submit(j); }

TInt CService::Search(const TDesC& aQuery, const char* aFilter)
{
    NEWJOB(EReqSearch);
    j->iA = tc::ToUtf8(aQuery);
    yt::Str f = aFilter ? aFilter : "";
    j->iB = f;
    TRAP_IGNORE(iLibrary->AddSearchL(aQuery));
    return Submit(j);
}

TInt CService::SearchMore(const yt::Str& aCont)
{
    NEWJOB(EReqSearchMore);
    j->iA = aCont;
    return Submit(j);
}

TInt CService::Suggest(const TDesC& aText)
{
    NEWJOB(EReqSuggest);
    j->iA = tc::ToUtf8(aText);
    return Submit(j);
}

TInt CService::Browse(const TDesC8& aId, const TDesC8& aParams)
{
    NEWJOB(EReqBrowse);
    j->iA = tc::Str8(aId); j->iB = tc::Str8(aParams);
    return Submit(j);
}

TInt CService::BrowseMore(const yt::Str& aCont, TBool aNew)
{
    NEWJOB(EReqBrowseMore);
    j->iA = aCont;
    j->iN = aNew ? 1 : 0;
    return Submit(j);
}

TInt CService::Related(const TDesC8& aVideoId)
{
    NEWJOB(EReqRelated);
    j->iA = tc::Str8(aVideoId);
    return Submit(j);
}

TInt CService::Next(const TDesC8& aVideoId, const TDesC8& aPlaylistId)
{
    NEWJOB(EReqNext);
    j->iA = tc::Str8(aVideoId); j->iB = tc::Str8(aPlaylistId);
    return Submit(j);
}

TInt CService::Description(const TDesC8& aVideoId)
{
    NEWJOB(EReqLyrics);
    j->iA = tc::Str8(aVideoId);
    return Submit(j);
}

TInt CService::Comments(const TDesC8& aVideoId)
{
    NEWJOB(EReqComments);
    j->iA = tc::Str8(aVideoId);
    return Submit(j);
}


TInt CService::Library(TLibraryKind aKind)
{
    NEWJOB(EReqLibrary);
    j->iN = aKind;
    if (!SignedIn()) { j->iStage = -1; j->iErr = "Sign in first"; }
    return Submit(j);
}

TInt CService::Rate(const TDesC8& aVideoId, TRating aRating)
{
    NEWJOB(EReqRate);
    j->iA = tc::Str8(aVideoId);
    j->iN = aRating == ERateLike ? 1 : aRating == ERateDislike ? -1 : 0;
    if (!SignedIn()) { j->iStage = -1; j->iErr = "Sign in first"; }
    return Submit(j, EFalse);
}

TInt CService::Subscribe(const TDesC8& aChannelId, TBool aOn)
{
    NEWJOB(EReqSubscribe);
    j->iA = tc::Str8(aChannelId);
    j->iN = aOn ? 1 : 0;
    if (!SignedIn()) { j->iStage = -1; j->iErr = "Sign in first"; }
    return Submit(j, EFalse);
}

TInt CService::AddToPlaylist(const TDesC8& aPlaylistId, const TDesC8& aVideoId)
{
    NEWJOB(EReqPlaylistAdd);
    j->iA = tc::Str8(aPlaylistId); j->iB = tc::Str8(aVideoId);
    if (!SignedIn()) { j->iStage = -1; j->iErr = "Sign in first"; }
    return Submit(j, EFalse);
}

TInt CService::CreatePlaylist(const TDesC& aTitle, const TDesC8& aVideoId)
{
    NEWJOB(EReqPlaylistCreate);
    j->iA = tc::ToUtf8(aTitle); j->iB = tc::Str8(aVideoId);
    if (!SignedIn()) { j->iStage = -1; j->iErr = "Sign in first"; }
    return Submit(j, EFalse);
}

TInt CService::SignIn()
{
    NEWJOB(EReqAccount);
    yt::Str ck = auth::ReadCookieFile(iFs, KCookieFile);
    if (ck.empty()) {
        j->iStage = -1;
        j->iErr = "No sign-in cookie in E:\\Data\\RetroTube\\cookie.txt";
        return Submit(j);
    }
    iSession->SetCookie(ck);
    return Submit(j);
}

void CService::SignOut()
{
    iSession->SetCookie(yt::Str());
    iAccount = yt::Account();
    iFs.Delete(KCookieFile);
}

// ------------------------------------------------------------------ sending
void CService::SessionReady(TInt aErr)
{
    RPointerArray<TJob> w;
    for (TInt i = 0; i < iJobs.Count(); i++) if (iJobs[i]->iWaiting && iJobs[i]->iStage != -1) w.Append(iJobs[i]);
    for (TInt i = 0; i < w.Count(); i++) {
        if (iJobs.Find(w[i]) == KErrNotFound) continue;
        w[i]->iWaiting = EFalse;
        if (w[i]->iKind == EReqSession) {
            TInt req = w[i]->iReq;
            Drop(w[i]);
            iObs.SessionReady(req, aErr);
        } else SendJob(w[i]);
    }
    w.Close();
}

void CService::SendPart(TJob* aJob, const yt::Request& aReq, TInt aPart)
{
    TInt id = iHub->Send(*this, aJob->iReq * 4 + aPart, aReq, KNetPrioUser);
    if (id <= 0) {
        // report from this call chain only when nothing else is in flight; otherwise ignore the part
        aJob->iLeft--;
        if (aJob->iLeft <= 0) FailJob(aJob, id < 0 ? id : KErrGeneral, 0);
    }
}

void CService::SendJob(TJob* j)
{
    yt::Session& s = iSession->S();
    // music.youtube.com endpoints (account, playlist edits) want WEB_REMIX's own version
    yt::Session m = s;
    m.version = yt::Str();
    j->iLeft = 1;
    switch (j->iKind) {
    case EReqHome: SendPart(j, yt::VHomeRequest(s), 0); break;
    case EReqHomeMore: SendPart(j, yt::VMoreRequest(s, "browse", j->iA), 0); break;
    case EReqExplore: SendPart(j, yt::VSubscriptionsRequest(s), 0); break;
    case EReqSearch: SendPart(j, yt::VSearchRequest(s, j->iA, j->iB), 0); break;
    case EReqSearchMore: SendPart(j, yt::VMoreRequest(s, "search", j->iA), 0); break;
    case EReqSuggest: SendPart(j, yt::VSuggestRequest(j->iA), 0); break;
    case EReqBrowse: {
        const yt::Str& id = j->iA;
        if (id.size() > 2 && id.substr(0, 2) == "UC") SendPart(j, yt::VChannelVideosRequest(s, id), 0);
        else if (id.size() > 2 && id.substr(0, 2) == "VL") SendPart(j, yt::VPlaylistRequest(s, id.substr(2)), 0);
        else SendPart(j, yt::VBrowseRequest(s, id, j->iB), 0);
        break; }
    case EReqBrowseMore: SendPart(j, yt::VMoreRequest(s, "browse", j->iA), 0); break;
    case EReqRelated: SendPart(j, yt::VNextRequest(s, j->iA), 0); break;
    case EReqNext: SendPart(j, yt::VNextRequest(s, j->iA, j->iB), 0); break;
    case EReqLyrics: SendPart(j, yt::VNextRequest(s, j->iA), 0); break;
    case EReqComments:
        if (j->iStage == 0) SendPart(j, yt::VNextRequest(s, j->iA), 0);
        else SendPart(j, yt::VMoreRequest(s, "next", j->iC), 0);
        break;
    case EReqLibrary: {
        switch (j->iN) {
        case ELibAlbums: SendPart(j, yt::VWatchLaterRequest(s), 0); break;
        case ELibArtists: SendPart(j, yt::VBrowseRequest(s, "FEchannels"), 0); break;
        case ELibSongs: SendPart(j, yt::VLikedRequest(s), 0); break;
        case ELibHistoryYt: SendPart(j, yt::VHistoryRequest(s), 0); break;
        default: SendPart(j, yt::VBrowseRequest(s, "FEplaylist_aggregation"), 0); break;
        }
        break; }
    case EReqAccount: SendPart(j, yt::AccountRequest(m), 0); break;
    case EReqRate: SendPart(j, yt::VLikeRequest(s, j->iA, j->iN), 0); break;
    case EReqSubscribe: SendPart(j, yt::VSubscribeRequest(s, j->iA, j->iN != 0), 0); break;
    case EReqPlaylistAdd: SendPart(j, yt::PlaylistAddRequest(m, j->iA, j->iB), 0); break;
    case EReqPlaylistCreate: SendPart(j, yt::PlaylistCreateRequest(m, j->iA, j->iB), 0); break;
    default: break;
    }
}

void CService::FailJob(TJob* j, TInt aErr, TInt aHttp)
{
    TBuf<96> m;
    ErrText(aErr, aHttp, m);
    TInt req = j->iReq; TInt kind = j->iKind;
    Drop(j);
    LogF("req %d kind %d failed: net %d http %d", req, kind, aErr, aHttp);
    iObs.ServiceError(req, (TReqKind)kind, m);
}

void CService::NetReply(TInt aTag, TInt aErr, TInt aHttp, const TDesC8& aBody)
{
    TJob* j = FindJob(aTag / 4);
    if (!j) return;
    TInt part = aTag & 3;
    (void)part;
    if (aErr != KErrNone) {
        FailJob(j, aErr, aHttp);
        return;
    }
    Deliver(j, part, yt::Str((const char*)aBody.Ptr(), (size_t)aBody.Length()));
}

// parse + hand to the observer (ytv answers, shown through the ytm structures, see core/vconv.h)
void CService::Deliver(TJob* j, TInt /*aPart*/, const yt::Str& aBody)
{
    TInt req = j->iReq;
    switch (j->iKind) {
    case EReqHome: case EReqHomeMore: {
        yt::VFeed f;
        TBool more = j->iKind == EReqHomeMore;
        TBool ok = yt::ParseVFeed(aBody, f);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, more ? EReqHomeMore : EReqHome, _L("Unreadable answer")); return; }
        yt::Home h;
        yt::Shelf sh;
        yt::VFeedToShelf(f, more ? yt::Str() : yt::Str("Recommended"), sh);
        h.cont = f.cont;
        if (sh.items.size()) h.shelves.push_back(sh);
        iObs.HomeReady(req, h, more);
        return; }
    case EReqExplore: {
        yt::VFeed f;
        TBool ok = yt::ParseVFeed(aBody, f);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, EReqExplore, _L("Unreadable answer")); return; }
        yt::Vec<yt::Shelf> out;
        yt::Shelf sh;
        yt::VFeedToShelf(f, "Subscriptions", sh);
        if (sh.items.size()) out.push_back(sh);
        if (out.size() == 0) { iObs.ServiceError(req, EReqExplore, _L("No new videos from your subscriptions")); return; }
        iObs.ExploreReady(req, out);
        return; }
    case EReqSearch: case EReqSearchMore: {
        yt::VFeed f;
        TBool more = j->iKind == EReqSearchMore;
        TBool ok = yt::ParseVFeed(aBody, f);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, more ? EReqSearchMore : EReqSearch, _L("Unreadable answer")); return; }
        yt::Vec<yt::Item> items;
        yt::VItemsToItems(f.items, items);
        iObs.SearchReady(req, items, f.cont, more);
        return; }
    case EReqSuggest: {
        yt::Vec<yt::Str> t;
        TBool ok = yt::ParseVSuggest(aBody, t);
        Drop(j);
        if (ok) iObs.SuggestReady(req, t);
        return; }
    case EReqBrowse: {
        const yt::Str id = j->iA;
        Drop(j);
        yt::Page pg;
        TBool ok;
        if (id.size() > 2 && id.substr(0, 2) == "UC") {
            yt::VChannel ch;
            ok = yt::ParseVChannel(aBody, ch);
            if (ok) yt::VChannelToPage(ch, pg);
        } else if (id.size() > 2 && id.substr(0, 2) == "VL") {
            yt::VPlaylist p;
            ok = yt::ParseVPlaylist(aBody, p);
            if (ok) yt::VPlaylistToPage(p, pg);
        } else {
            yt::VFeed f;
            ok = yt::ParseVFeed(aBody, f);
            if (ok) { yt::Shelf sh; yt::VFeedToShelf(f, "", sh); pg.shelves.push_back(sh); }
        }
        if (!ok) { iObs.ServiceError(req, EReqBrowse, _L("Unreadable answer")); return; }
        iObs.PageReady(req, EReqBrowse, pg);
        return; }
    case EReqBrowseMore: {
        yt::VFeed f;
        TBool ok = yt::ParseVFeed(aBody, f);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, EReqBrowseMore, _L("Unreadable answer")); return; }
        yt::Vec<yt::Item> items;
        yt::VItemsToItems(f.items, items);
        iObs.PageMoreReady(req, items, f.cont, ETrue);
        return; }
    case EReqRelated: {
        yt::VWatch w;
        TBool ok = yt::ParseVWatch(aBody, w);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, EReqRelated, _L("Unreadable answer")); return; }
        yt::Page pg;
        yt::VWatchToPage(w, pg);
        iLastWatch = w.id;
        iLastLikeStatus = w.likeStatus;
        iLastLikes = w.likes;
        iObs.PageReady(req, EReqRelated, pg);
        return; }
    case EReqNext: {
        // the queue for autoplay: the video first, then its related videos
        yt::VWatch w;
        const yt::Str vid = j->iA;
        TBool ok = yt::ParseVWatch(aBody, w);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, EReqNext, _L("Unreadable answer")); return; }
        iLastWatch = vid;               // the video screen's like / dislike reads these
        iLastLikeStatus = w.likeStatus;
        iLastLikes = w.likes;
        iLastViews = w.shortViews.empty() ? w.views : w.shortViews;
        iLastAge = w.age.empty() ? w.date : w.age;
        iLastChannel = w.channel;
        iLastChannelId = w.channelId;
        iLastChannelThumb = w.channelThumb;
        iLastSubs = w.subs;
        iLastDesc = w.description;
        iLastSubscribed = w.subscribed;
        yt::Vec<yt::Item> items;
        yt::Item first;
        first.kind = yt::KVideo;
        first.id = vid;
        first.title = w.title;
        first.artist = w.channel;
        first.sub = w.channel;
        first.thumb = yt::VideoThumb(vid);
        items.push_back(first);
        for (size_t i = 0; i < w.related.size(); i++)
            if (yt::Playable(w.related[i])) items.push_back(yt::VToItem(w.related[i]));
        iObs.QueueReady(req, items);
        return; }
    case EReqLyrics: {
        yt::VWatch w;
        TBool ok = yt::ParseVWatch(aBody, w);
        Drop(j);
        yt::Lyrics ly;
        if (ok) yt::VWatchDescription(w, ly);
        iObs.LyricsReady(req, ok && ly.lines.size() > 0, ly);
        return; }
    case EReqComments: {
        if (j->iStage == 0) {
            yt::VWatch w;
            if (!yt::ParseVWatch(aBody, w) || w.commentsCont.empty()) {
                Drop(j);
                iObs.ServiceError(req, EReqComments, _L("Comments are off for this video"));
                return;
            }
            j->iC = w.commentsCont;
            j->iStage = 1;
            SendJob(j);
            return;
        }
        yt::VComments c;
        TBool ok = yt::ParseVComments(aBody, c);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, EReqComments, _L("Unreadable answer")); return; }
        yt::Page pg;
        pg.title = "Comments";
        pg.sub = c.count;
        yt::Shelf sh;
        sh.list = true;
        yt::VCommentsToItems(c, sh.items);
        pg.shelves.push_back(sh);
        iObs.PageReady(req, EReqComments, pg);
        return; }
    case EReqLibrary: {
        yt::VFeed f;
        TLibraryKind k = (TLibraryKind)j->iN;
        TBool ok = yt::ParseVFeed(aBody, f);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, EReqLibrary, _L("Unreadable answer")); return; }
        yt::Vec<yt::Shelf> sh;
        yt::Shelf one;
        yt::VFeedToShelf(f, "", one);
        sh.push_back(one);
        iObs.LibraryReady(req, k, sh, f.cont);
        return; }
    case EReqAccount: {
        yt::Account a;
        TBool ok = yt::ParseAccount(aBody, a);
        Drop(j);
        if (ok) { iAccount = a; iObs.AccountReady(req, ETrue, a); }
        else {
            iSession->SetCookie(yt::Str());     // the cookie is not valid (any more)
            iAccount = yt::Account();
            iObs.AccountReady(req, EFalse, iAccount);
        }
        return; }
    case EReqRate: case EReqPlaylistAdd: case EReqSubscribe: {
        TReqKind k = (TReqKind)j->iKind;
        TBool ok = j->iKind != EReqPlaylistAdd ? yt::ParseOk(aBody) : yt::ParsePlaylistEdit(aBody);
        Drop(j);
        iObs.ActionDone(req, k, ok, yt::Str());
        return; }
    case EReqPlaylistCreate: {
        yt::Str id;
        TBool ok = yt::ParsePlaylistCreate(aBody, id);
        Drop(j);
        iObs.ActionDone(req, EReqPlaylistCreate, ok, id);
        return; }
    default:
        Drop(j);
        return;
    }
}
