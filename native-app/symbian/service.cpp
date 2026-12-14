#include "service.h"
#include "auth.h"
#include "textconv.h"
#include "log.h"

_LIT(KCookieDirNote, "No sign-in cookie in E:\\Data\\RetroYTM\\cookie.txt");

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
    case EReqRate: case EReqPlaylistAdd: case EReqPlaylistCreate: return 0;   // mutations never supersede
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
    j->iB = aFilter ? aFilter : "";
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

TInt CService::Lyrics(const TDesC& aTitle, const TDesC& aArtist, const TDesC& aAlbum, TInt aSecs)
{
    NEWJOB(EReqLyrics);
    j->iA = tc::ToUtf8(aTitle); j->iB = tc::ToUtf8(aArtist); j->iC = tc::ToUtf8(aAlbum); j->iN = aSecs;
    return Submit(j);
}


TInt CService::Library(TLibraryKind aKind)
{
    static const char* const KIds[] = { "FEmusic_liked_playlists", "FEmusic_liked_albums",
                                        "FEmusic_library_corpus_artists", "FEmusic_liked_videos" };
    NEWJOB(EReqLibrary);
    j->iA = KIds[aKind < 0 || aKind > 3 ? 0 : aKind];
    j->iN = aKind;
    if (!SignedIn()) { j->iStage = -1; j->iErr = "Sign in first"; }
    return Submit(j);
}

TInt CService::Rate(const TDesC8& aVideoId, TRating aRating)
{
    NEWJOB(EReqRate);
    j->iA = tc::Str8(aVideoId);
    j->iB = aRating == ERateLike ? "like" : aRating == ERateDislike ? "dislike" : "none";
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
        j->iErr = "No sign-in cookie in E:\\Data\\RetroYTM\\cookie.txt";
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
    j->iLeft = 1;
    switch (j->iKind) {
    case EReqHome:
        SendPart(j, j->iA.empty() ? yt::HomeRequest(s) : yt::BrowseRequest(s, "FEmusic_home", j->iA), 0); break;
    case EReqHomeMore: SendPart(j, yt::HomeMoreRequest(s, j->iA), 0); break;
    case EReqExplore:
        j->iLeft = 3;
        j->iShelves.clear();
        SendPart(j, yt::ExploreRequest(s), 0);
        if (iJobs.Find(j) != KErrNotFound) SendPart(j, yt::BrowseRequest(s, "FEmusic_charts"), 1);
        if (iJobs.Find(j) != KErrNotFound) SendPart(j, yt::BrowseRequest(s, "FEmusic_moods_and_genres"), 2);
        break;
    case EReqSearch: SendPart(j, yt::SearchRequest(s, j->iA, j->iB.c_str()), 0); break;
    case EReqSearchMore: SendPart(j, yt::SearchMoreRequest(s, j->iA), 0); break;
    case EReqSuggest: SendPart(j, yt::SuggestRequest(s, j->iA), 0); break;
    case EReqBrowse: SendPart(j, yt::BrowseRequest(s, j->iA, j->iB), 0); break;
    case EReqBrowseMore: SendPart(j, yt::BrowseMoreRequest(s, j->iA, j->iN != 0), 0); break;
    case EReqRelated:
        if (j->iStage == 0) SendPart(j, yt::NextRequest(s, j->iA, ""), 0);
        else SendPart(j, yt::BrowseRequest(s, j->iC), 0);
        break;
    case EReqNext: SendPart(j, yt::NextRequest(s, j->iA, j->iB), 0); break;
    case EReqLyrics:
        if (j->iStage == 0) SendPart(j, yt::LyricsRequest(j->iA, j->iB, j->iC, j->iN), 0);
        else SendPart(j, yt::LyricsSearchRequest(j->iA, j->iB), 0);
        break;
    case EReqLibrary: SendPart(j, yt::LibraryRequest(s, j->iA), 0); break;
    case EReqAccount: SendPart(j, yt::AccountRequest(s), 0); break;
    case EReqRate: SendPart(j, yt::RateRequest(s, j->iA, j->iB), 0); break;
    case EReqPlaylistAdd: SendPart(j, yt::PlaylistAddRequest(s, j->iA, j->iB), 0); break;
    case EReqPlaylistCreate: SendPart(j, yt::PlaylistCreateRequest(s, j->iA, j->iB), 0); break;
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
    if (aErr != KErrNone) {
        if (j->iKind == EReqLyrics && j->iStage == 0) {        // no exact match: LRCLIB search
            j->iStage = 1;
            SendJob(j);
            return;
        }
        if (j->iKind == EReqLyrics && aHttp == 404) {
            TInt req = j->iReq;
            Drop(j);
            yt::Lyrics none;
            iObs.LyricsReady(req, EFalse, none);
            return;
        }
        if (j->iKind == EReqExplore) {          // one part failed: keep the others
            j->iLeft--;
            if (j->iLeft > 0) return;
            if (j->iShelves.size() == 0) { FailJob(j, aErr, aHttp); return; }
            Deliver(j, -1, yt::Str());
            return;
        }
        FailJob(j, aErr, aHttp);
        return;
    }
    Deliver(j, part, yt::Str((const char*)aBody.Ptr(), (size_t)aBody.Length()));
}

// parse + hand to the observer. aPart -1: explore finished with what it has.
void CService::Deliver(TJob* j, TInt aPart, const yt::Str& aBody)
{
    TInt req = j->iReq;
    switch (j->iKind) {
    case EReqHome: case EReqHomeMore: {
        yt::Home h;
        TBool more = j->iKind == EReqHomeMore;
        TBool ok = more ? yt::ParseFeed(aBody, h.shelves, h.cont) : yt::ParseHome(aBody, h);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, more ? EReqHomeMore : EReqHome, _L("Unreadable answer")); return; }
        iObs.HomeReady(req, h, more);
        return; }
    case EReqExplore: {
        if (aPart >= 0) {
            yt::Vec<yt::Shelf> sh;
            yt::Str cont;
            if (yt::ParseFeed(aBody, sh, cont)) {
                // keep explore, charts, moods in request order: parts arrive in any order, so tag them
                for (size_t i = 0; i < sh.size(); i++) j->iShelves.push_back(sh[i]);
            }
            if (--j->iLeft > 0) return;
        }
        yt::Vec<yt::Shelf> out = j->iShelves;
        Drop(j);
        if (out.size() == 0) { iObs.ServiceError(req, EReqExplore, _L("Nothing found")); return; }
        iObs.ExploreReady(req, out);
        return; }
    case EReqSearch: case EReqSearchMore: {
        yt::Vec<yt::Item> items;
        yt::Str cont;
        TBool more = j->iKind == EReqSearchMore;
        TBool ok = yt::ParseSearch(aBody, items, cont);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, more ? EReqSearchMore : EReqSearch, _L("Unreadable answer")); return; }
        iObs.SearchReady(req, items, cont, more);
        return; }
    case EReqSuggest: {
        yt::Vec<yt::Str> t;
        TBool ok = yt::ParseSuggest(aBody, t);
        Drop(j);
        if (ok) iObs.SuggestReady(req, t);
        return; }
    case EReqBrowse: {
        yt::Page pg;
        TBool ok = yt::ParseBrowse(aBody, pg);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, EReqBrowse, _L("Unreadable answer")); return; }
        iObs.PageReady(req, EReqBrowse, pg);
        return; }
    case EReqBrowseMore: {
        yt::Vec<yt::Item> items;
        yt::Str cont;
        bool isNew = false;
        TBool ok = yt::ParseBrowseMore(aBody, items, cont, isNew);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, EReqBrowseMore, _L("Unreadable answer")); return; }
        TBool nw = isNew;
        iObs.PageMoreReady(req, items, cont, nw);
        return; }
    case EReqRelated: {
        if (j->iStage == 0) {
            yt::NextInfo ni;
            if (!yt::ParseNextFull(aBody, ni) || ni.related.empty()) {
                Drop(j);
                iObs.ServiceError(req, EReqRelated, _L("No related songs"));
                return;
            }
            j->iC = ni.related;
            j->iStage = 1;
            SendJob(j);
            return;
        }
        yt::Page pg;
        TBool ok = yt::ParseBrowse(aBody, pg);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, EReqRelated, _L("Unreadable answer")); return; }
        iObs.PageReady(req, EReqRelated, pg);
        return; }
    case EReqNext: {
        yt::Vec<yt::Item> items;
        TBool ok = yt::ParseNext(aBody, items);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, EReqNext, _L("Unreadable answer")); return; }
        iObs.QueueReady(req, items);
        return; }
    case EReqLyrics: {
        yt::Lyrics ly;
        TBool ok = yt::ParseLyrics(aBody, ly) && ly.lines.size() > 0;
        if (!ok && j->iStage == 0) { j->iStage = 1; SendJob(j); return; }
        Drop(j);
        iObs.LyricsReady(req, ok, ly);
        return; }
    case EReqLibrary: {
        yt::Vec<yt::Shelf> sh;
        yt::Str cont;
        TLibraryKind k = (TLibraryKind)j->iN;
        TBool ok = yt::ParseLibrary(aBody, sh, cont);
        Drop(j);
        if (!ok) { iObs.ServiceError(req, EReqLibrary, _L("Unreadable answer")); return; }
        iObs.LibraryReady(req, k, sh, cont);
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
    case EReqRate: case EReqPlaylistAdd: {
        TReqKind k = (TReqKind)j->iKind;
        TBool ok = j->iKind == EReqRate ? yt::ParseOk(aBody) : yt::ParsePlaylistEdit(aBody);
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
