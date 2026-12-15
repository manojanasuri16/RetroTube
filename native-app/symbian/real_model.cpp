// real_model: see real_model.h
#include <aknlistquerydialog.h>
#include <aknquerydialog.h>
#include <aknpopupheadingpane.h>
#include <commdb.h>
#include <e32math.h>
#include <retrotube.rsg>
#include "real_model.h"
#include "ui_page.h"
#include "ui_thumbs.h"
#include "ui_text.h"
#include "app.hrh"
#include "textconv.h"
#include "id3.h"
#include "log.h"
#include "ui_log.h"
#include "auth.h"

// list page keys (MUiHost::HostListL)
enum TListKey
    {
    EKeyLiked = KListKeyLiked, EKeyHistory, EKeyLocal, EKeyDownloads, EKeyCached,
    EKeyYtPlaylists, EKeyYtAlbums, EKeyYtArtists, EKeyYtSongs,
    EKeyLocalHub, EKeyLocalSel, EKeyYtHistory, EKeyVideos
    };
// extra library rows (beside TUiLibKey)
enum { ELibYtLiked = 20, ELibYtAlbums, ELibYtArtists, ELibYtSongs, ELibSignIn, ELibYtHistory, ELibVideos };
// settings rows (KSetBench / KSetExit come from ui_page.h)
enum TSetKey
    {
    ESkSignIn = 1, ESkSignOut, ESkLb, ESkAutoplay, ESkSleep, ESkRomanize, ESkMusicDirs, ESkRescan,
    ESkDlDir, ESkRetryDl, ESkClear, ESkAp, ESkFake, ESkAbout, ESkStartOn, ESkQuality
    };

_LIT(KCookieHint, "Put cookie.txt in E:\\Data\\RetroTube, then tap");

static void ResetShelves(TAny* aPtr) { static_cast<RPointerArray<CUiShelf>*>(aPtr)->ResetAndDestroy(); }
static void ResetItems(TAny* aPtr) { static_cast<RPointerArray<CUiItem>*>(aPtr)->ResetAndDestroy(); }

static const char* FilterKey(TInt aFilter)
    {
    // the search chips All / Videos / Channels / Playlists / Latest (upload date)
    static const char* const K[] = { "", "videos", "channels", "playlists", "new" };
    return K[aFilter < 0 || aFilter > 4 ? 0 : aFilter];
    }

static TInt UiKind(yt::Kind aKind)
    {
    switch (aKind)
        {
        case yt::KSong: return EKindSong;
        case yt::KVideo: return EKindVideo;
        case yt::KAlbum: return EKindAlbum;
        case yt::KPlaylist: return EKindPlaylist;
        case yt::KArtist: return EKindArtist;
        case yt::KMood: return EKindMood;
        case yt::KOther: return EKindText;     // comments (feeds drop KOther in core/vconv)
        default: return -1;
        }
    }

static TBool SameId(const TDesC8& a8, const TDesC& a16)
    {
    if (a8.Length() != a16.Length()) return EFalse;
    for (TInt i = 0; i < a8.Length(); i++) if (a8[i] != a16[i]) return EFalse;
    return ETrue;
    }

// ------------------------------------------------------------------ life
CRealModel* CRealModel::NewL(RFs& aFs)
    {
    CRealModel* self = new (ELeave) CRealModel(aFs);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
    }

CRealModel::CRealModel(RFs& aFs) : iFs(aFs), iFg(ETrue), iChip(-1), iLastSec(-1), iScrobbleSec(-1),
    iSleepEnd(0)
    {
    }

void CRealModel::ConstructL()
    {
    LogLine("boot: model service");
    iSvc = CService::NewL(iFs, KDataDirDefault, *this, _L8(RT_VERSION));
    iSvc->SetThumbObserver(this);
    if (iSvc->HasLocal()) iSvc->Local().SetObserver(this);
    LogLine("boot: model player");
    iPlayer = CPlayer::NewL(*this, iFs, iSvc->DataDir(), &iSvc->Streams(), &iSvc->Segments());
    LogLine("boot: model callbacks");
    iDefer = new (ELeave) CAsyncCallBack(TCallBack(DeferCb, this), CActive::EPriorityStandard);
    iThumbCb = new (ELeave) CAsyncCallBack(TCallBack(ThumbCb, this), CActive::EPriorityLow);
    LogLine("boot: model video");
    iDlObs.iModel = this;
    iWatch = CVideoFetch::NewL(iSvc->Hub(), iSvc->Session(), iFs, *this);
    iDl = CVideoFetch::NewL(iSvc->Hub(), iSvc->Session(), iFs, iDlObs);
    }

CRealModel::~CRealModel()
    {
    if (iPlayer) iPlayer->SetKeyTarget(NULL);
    if (iVideo) iVideo->Hide();
    if (iHost) iHost->HostWatch(NULL);
    delete iVideo;
    delete iWatchInfo;
    delete iWatch;          // before the service: they cancel their requests on its hub
    delete iDl;
    delete iVideoItem;
    iVideoNext.ResetAndDestroy();
    iComments.ResetAndDestroy();
    delete iCommentsMsg;
    delete iCommentsFor;
    iDlQueue.ResetAndDestroy();
    delete iLocalSel;
    if (iPlayer && iSvc) SaveResume();
    if (iPlayer) iPlayer->Stop();
    delete iPlayer;
    delete iSvc;
    delete iDefer;
    delete iThumbCb;
    iThumbQ.ResetAndDestroy();
    for (TInt f = 0; f < EFeedCount; f++) { iShelves[f].ResetAndDestroy(); delete iErr[f]; }
    iChipParams.ResetAndDestroy();
    iChipNames.ResetAndDestroy();
    iSuggest.ResetAndDestroy();
    delete iQuery;
    delete iDetailId;
    delete iCurrent;
    iQueue.ResetAndDestroy();
    delete iLyrics;
    delete iAddVid;
    }

void CRealModel::StartL()
    {
    LogLine("boot: model start settings");
    CSettings& st = iSvc->Settings();
    UiSetRomanize(st.iRomanize);
    iPlayer->SetVolume(st.iVolumeStep);
    iPlayer->SetRepeat(st.iRepeat);
    if (st.iShuffle) TRAP_IGNORE(iPlayer->SetShuffleL(ETrue));
    iPlayer->SetAutoplay(st.iAutoplay);
    iPlayer->SetTagger(this);
    iPlayer->SetExportDir(st.iDownloadDir);
    if (st.iDownloadDir.Length()) LogF("boot: exported %d pending downloads", iPlayer->ExportSaved());
    LogLine("boot: model start volkeys");
    TInt err = iPlayer->StartVolumeKeys();
    if (err != KErrNone) LogF("boot: model start volkeys failed %d", err);
    LogF("model: start, volume keys %d, %d local songs", err, iSvc->HasLocal() ? iSvc->Local().Count() : -1);
    TEntry e;
    if (iFs.Entry(KCookieFile, e) == KErrNone)
        {
        LogLine("boot: model start sign-in");
        SignIn(ETrue);
        }
    iStarted = ETrue;
    if (iHomeWaiting)
        {
        iHomeWaiting = EFalse;
        LogLine("boot: home feed");
        LoadHome();
        }
    RestoreResume();
    // start page: the downloaded videos when the last session had no network
    if (st.iLastOffline && iHost)
        {
        LogLine("boot: start on the downloaded videos (last session offline)");
        iOfflineSwitched = ETrue;
        TRAP_IGNORE(LibraryL(ELibVideos));
        }
    LogLine("boot: model started");
    }

// the first offline failure of a session: remember it and show the downloaded videos
void CRealModel::WentOffline()
    {
    CSettings& st = iSvc->Settings();
    if (!st.iLastOffline) { st.iLastOffline = ETrue; st.Save(); }
    if (iOfflineSwitched || !iHost) return;
    iOfflineSwitched = ETrue;
    LogLine("offline: showing the downloaded videos");
    // only over the start page: never pull the user away from where they went
    if (iHost->HostPageType() == EPageHome) TRAP_IGNORE(LibraryL(ELibVideos));
    }

void CRealModel::SaveResume()
    {
    const TQItem* c = iPlayer->Current();
    CSettings& st = iSvc->Settings();
    if (!c) return;
    TInt ms = iPlayer->PositionMs();
    if (st.iResumeId == c->iId && Abs(st.iResumeMs - ms) < 2000) return;
    st.iResumeId.Copy(c->iId);
    st.iResumeMs = ms;
    st.Save();
    }

// last song (a local file, or a song kept on the phone) and its position, paused
void CRealModel::RestoreResume()
    {
    CSettings& st = iSvc->Settings();
    if (st.iResumeId.Length() == 0 || iPlayer->Current()) return;
    RQItemArray items;
    TInt idx = -1;
    if (iSvc->HasLocal() && iSvc->Local().FindId(st.iResumeId))
        {
        CLocalScan& ls = iSvc->Local();
        for (TInt i = 0; i < ls.Count(); i++)
            {
            TQItem q;
            ls.ToItem(i, q);
            if (q.iId == st.iResumeId) idx = items.Count();
            if (items.Append(q) != KErrNone) break;
            }
        }
    else if (iPlayer->IsSaved(st.iResumeId) || iPlayer->IsCached(st.iResumeId))
        {
        const RQItemArray& h = iPlayer->History();
        for (TInt i = 0; i < h.Count(); i++)
            if (h[i].iId == st.iResumeId) { idx = 0; items.Append(h[i]); break; }
        }
    if (idx >= 0 && idx < items.Count())
        {
        TRAPD(err, iPlayer->PlayQueueL(items, idx));
        if (err == KErrNone) iPlayer->PrepareAt(st.iResumeMs);
        LogF("boot: resume song %d of %d at %d ms (%d)", idx, items.Count(), st.iResumeMs, err);
        SyncPlayer(ETrue);
        }
    items.Close();
    }

void CRealModel::SetForeground(TBool aFg)
    {
    iFg = aFg;
    if (aFg) Notify(EChgPlayer | EChgPosition);    // catch up what was skipped
    }

void CRealModel::Notify(TInt aWhat, TInt aFeed)
    {
    if (iObs) iObs->ModelChanged(aWhat, aFeed);
    }

void CRealModel::Toast(const TDesC& aText)
    {
    if (iHost && iFg) iHost->HostToast(aText);
    }

// ------------------------------------------------------------------ glue
CUiItem* CRealModel::ItemL(const yt::Item& aIt, const yt::Str* aThumb)
    {
    TInt kind = UiKind(aIt.kind);
    if (kind < 0) return NULL;
    const yt::Str& thumb = aIt.thumb.empty() && aThumb ? *aThumb : aIt.thumb;
    CUiItem* it = CUiItem::NewL(kind, aIt.id.c_str(), aIt.title.c_str(), aIt.artist.c_str(), NULL,
                                aIt.sub.c_str(), thumb.c_str(), aIt.durSecs);
    CleanupStack::PushL(it);
    it->iColor = (TUint32)aIt.color;
    if (!aIt.plid.empty()) it->iPlid = tc::Ptr8(aIt.plid).AllocL();
    if (!aIt.params.empty()) it->iParams = tc::Ptr8(aIt.params).AllocL();
    if (!aIt.avatar.empty()) it->iAvatar = tc::Ptr8(aIt.avatar).AllocL();
    if (aIt.kind != yt::KVideo || aIt.durSecs <= 0)
        {
        // live / upcoming videos and playlist counts get a badge on the thumbnail
        const yt::Str& b = aIt.kind == yt::KVideo ? aIt.dur : yt::Str();
        if (!b.empty()) it->iBadge = UiTextL(b.c_str());
        }
    if (UiRomanizeOn())
        {
        it->iRawTitle = tc::Ptr8(aIt.title).AllocL();
        it->iRawArtist = tc::Ptr8(aIt.artist.empty() ? aIt.sub : aIt.artist).AllocL();
        }
    CleanupStack::Pop(it);
    return it;
    }

CUiItem* CRealModel::ItemL(const TQItem& aQ)
    {
    yt::Str id, t, a, al;
    tc::ToUtf8(aQ.iId, id);
    tc::ToUtf8(aQ.iTitle, t);
    tc::ToUtf8(aQ.iArtist, a);
    tc::ToUtf8(aQ.iAlbum, al);
    yt::Str th = tc::Str8(aQ.iThumb);
    CUiItem* it = CUiItem::NewL(aQ.iKind == EQVideo ? EKindVideo : EKindSong, id.c_str(), t.c_str(),
                                a.c_str(), al.c_str(), NULL, th.c_str(), aQ.iDurSecs);
    if (UiRomanizeOn())
        {
        CleanupStack::PushL(it);
        it->iRawTitle = tc::Ptr8(t).AllocL();
        it->iRawArtist = tc::Ptr8(a).AllocL();
        CleanupStack::Pop(it);
        }
    return it;
    }

void CRealModel::ToQ(const CUiItem& aIt, TQItem& aQ)
    {
    aQ = TQItem();
    tc::ToUtf16(*aIt.iId, aQ.iId);
    if (aIt.iRawTitle) tc::ToUtf16(*aIt.iRawTitle, aQ.iTitle);
    else aQ.iTitle.Copy(aIt.iTitle->Left(aQ.iTitle.MaxLength()));
    if (aIt.iRawArtist) tc::ToUtf16(*aIt.iRawArtist, aQ.iArtist);
    else aQ.iArtist.Copy((aIt.iArtist->Length() ? *aIt.iArtist : *aIt.iSub).Left(aQ.iArtist.MaxLength()));
    aQ.iAlbum.Copy(aIt.iAlbum->Left(aQ.iAlbum.MaxLength()));
    if (aIt.iThumb->Length() <= aQ.iThumb.MaxLength()) aQ.iThumb.Copy(*aIt.iThumb);
    aQ.iDurSecs = aIt.iDurSecs;
    aQ.iKind = aIt.iKind == EKindVideo ? EQVideo : EQSong;
    if (yt::IsLocalId(tc::Str8(*aIt.iId)))
        {
        const CLocalSong* s = iSvc->HasLocal() ? iSvc->Local().FindId(aQ.iId) : NULL;
        if (s && s->iPath) aQ.iPath.Copy(s->iPath->Left(aQ.iPath.MaxLength()));
        }
    }

void CRealModel::ShelvesL(const yt::Vec<yt::Shelf>& aIn, RPointerArray<CUiShelf>& aOut, const yt::Str* aThumb)
    {
    for (size_t s = 0; s < aIn.size(); s++)
        {
        const yt::Shelf& in = aIn[s];
        CUiShelf* sh = CUiShelf::NewL(in.title.c_str(), in.list ? EShelfList : EShelfRow);
        CleanupStack::PushL(sh);
        if (!in.strap.empty()) sh->iStrap = UiTextL(in.strap.c_str());
        for (size_t i = 0; i < in.items.size(); i++)
            {
            CUiItem* it = ItemL(in.items[i], aThumb);
            if (!it) continue;
            CleanupStack::PushL(it);
            sh->AppendL(it);
            CleanupStack::Pop(it);
            }
        if (sh->iItems.Count()) { aOut.AppendL(sh); CleanupStack::Pop(sh); }
        else CleanupStack::PopAndDestroy(sh);
        }
    }

void CRealModel::SetFeed(TInt aFeed, RPointerArray<CUiShelf>& aNew, TInt aState)
    {
    iShelves[aFeed].ResetAndDestroy();
    for (TInt i = 0; i < aNew.Count(); i++)
        if (iShelves[aFeed].Append(aNew[i]) != KErrNone) delete aNew[i];
    aNew.Reset();
    iState[aFeed] = aState;
    iReq[aFeed] = 0;
    Notify(EChgFeed, aFeed);
    }

void CRealModel::SetFeedError(TInt aFeed, const TDesC& aPrefix, const TDesC& aMsg)
    {
    delete iErr[aFeed];
    iErr[aFeed] = HBufC::New(aPrefix.Length() + aMsg.Length());
    if (iErr[aFeed]) { iErr[aFeed]->Des().Copy(aPrefix); iErr[aFeed]->Des().Append(aMsg); }
    iShelves[aFeed].ResetAndDestroy();
    iState[aFeed] = ELoadError;
    iReq[aFeed] = 0;
    Notify(EChgFeed, aFeed);
    }

void CRealModel::Busy(TInt aFeed, TInt aReq)
    {
    iShelves[aFeed].ResetAndDestroy();
    if (aReq <= 0) { SetFeedError(aFeed, _L("Could not load: "), _L("out of memory")); return; }
    iReq[aFeed] = aReq;
    iState[aFeed] = ELoadBusy;
    Notify(EChgFeed, aFeed);
    }

// ------------------------------------------------------------------ feeds
TInt CRealModel::Feed(TInt aFeed, const RPointerArray<CUiShelf>*& aShelves)
    {
    if (aFeed < 0 || aFeed >= EFeedCount) { aShelves = NULL; return ELoadNone; }
    aShelves = &iShelves[aFeed];
    return iState[aFeed];
    }

const TDesC& CRealModel::FeedError(TInt aFeed)
    {
    if (aFeed >= 0 && aFeed < EFeedCount && iErr[aFeed]) return *iErr[aFeed];
    return KNullDesC;
    }

void CRealModel::LoadHome()
    {
    if (!iStarted)
        {
        // the first page asks while the app is still starting, before the cookie is read:
        // show it loading and fetch it once the start has signed in
        iHomeWaiting = ETrue;
        iShelves[EFeedHome].ResetAndDestroy();
        iState[EFeedHome] = ELoadBusy;
        iReq[EFeedHome] = 0;
        Notify(EChgFeed, EFeedHome);
        return;
        }
    iHomeRetryIn = 0;
    if (!iSvc->SignedIn())
        {
        // YouTube gives a signed-out visitor an empty home feed: say what to do instead
        SetFeedError(EFeedHome, _L("Search works without an account. For your home feed, put cookie.txt in "
                                   "E:\\Data\\RetroTube and tap You, then Sign in."), KNullDesC);
        return;
        }
    TPtrC8 chip(KNullDesC8);
    if (iChip >= 0 && iChip < iChipParams.Count()) chip.Set(*iChipParams[iChip]);
    iHomeCont = yt::Str();
    if (iMoreReq) { iSvc->Cancel(iMoreReq); iMoreReq = 0; }
    Busy(EFeedHome, iSvc->Home(chip));
    }

void CRealModel::Request(TInt aFeed, const CUiItem* aItem, const TDesC& aQuery, TInt aFilter)
    {
    if (iSvc->Hub().Net().Offline()) iSvc->Hub().Net().RetryNow();   // asked by the user: try once now
    switch (aFeed)
        {
    case EFeedHome:
        LoadHome();
        break;
    case EFeedExplore:
        Busy(EFeedExplore, iSvc->Explore());
        break;
    case EFeedSearch:
        {
        HBufC* q = aQuery.Alloc();
        if (!q) return;
        delete iQuery;
        iQuery = q;
        iFilter = aFilter;
        iSearchCont = yt::Str();
        iSuggest.ResetAndDestroy();
        if (iMoreReq) { iSvc->Cancel(iMoreReq); iMoreReq = 0; }
        if (aQuery.Length() == 0) { iShelves[aFeed].ResetAndDestroy(); iState[aFeed] = ELoadNone; Notify(EChgFeed, aFeed); return; }
        Busy(EFeedSearch, iSvc->Search(aQuery, FilterKey(aFilter)));
        iSuggestReq = iSvc->Suggest(aQuery);
        Notify(EChgLibrary);             // recent searches changed
        break;
        }
    case EFeedDetail:
        {
        if (!aItem || aItem->iId->Length() == 0 || aItem->iKind == EKindText) return;
        if (iDetailId && *iDetailId == *aItem->iId && (iState[aFeed] == ELoadOk || iState[aFeed] == ELoadBusy))
            return;
        HBufC8* id = aItem->iId->Alloc();
        if (!id) return;
        delete iDetailId;
        iDetailId = id;
        iDetailCont = yt::Str();
        if (iDetailMoreReq) { iSvc->Cancel(iDetailMoreReq); iDetailMoreReq = 0; }
        if (aItem->iId->Left(3) == KCommentsPrefix())
            Busy(EFeedDetail, iSvc->Comments(aItem->iId->Mid(3)));     // "CM:<video id>": its comments
        else
            Busy(EFeedDetail, iSvc->Browse(*aItem->iId, aItem->iParams ? *aItem->iParams : KNullDesC8()));
        break;
        }
    case EFeedRelated:
        {
        if (!aItem) return;
        TBuf<24> vid;
        tc::ToUtf16(*aItem->iId, vid);
        if (vid == iRelatedFor && iState[aFeed] != ELoadError && iState[aFeed] != ELoadNone) return;
        iRelatedFor = vid;
        if (yt::IsLocalId(tc::Str8(*aItem->iId)))
            {
            RPointerArray<CUiShelf> none;
            SetFeed(aFeed, none, ELoadOk);       // a file on the phone has no related songs
            return;
            }
        Busy(EFeedRelated, iSvc->Related(*aItem->iId));
        break;
        }
    default:
        break;
        }
    }

TBool CRealModel::CanMore(TInt aFeed)
    {
    if (aFeed == EFeedDetail) return !iDetailMoreReq && !iDetailCont.empty() && iState[EFeedDetail] == ELoadOk;
    if (iMoreReq) return EFalse;
    if (aFeed == EFeedHome) return !iHomeCont.empty();
    if (aFeed == EFeedSearch) return !iSearchCont.empty();
    return EFalse;
    }

TBool CRealModel::MoreBusy(TInt aFeed)
    {
    if (aFeed == EFeedDetail) return iDetailMoreReq != 0;
    return iMoreReq != 0;
    }

void CRealModel::More(TInt aFeed)
    {
    if (!CanMore(aFeed)) return;
    if (aFeed == EFeedDetail)
        {
        TInt r = iSvc->BrowseMore(iDetailCont, iDetailContNew);
        if (r > 0) iDetailMoreReq = r;
        else iDetailCont = yt::Str();
        return;
        }
    TInt r = aFeed == EFeedHome ? iSvc->HomeMore(iHomeCont) : iSvc->SearchMore(iSearchCont);
    if (r > 0) { iMoreReq = r; Notify(EChgFeed, aFeed); }
    }

TInt CRealModel::Strings(TInt aWhich, const RPointerArray<HBufC>*& aOut)
    {
    switch (aWhich)
        {
    case EStrRecent: aOut = &iSvc->Library().Searches(); return -1;
    case EStrSuggest: aOut = &iSuggest; return -1;
    case EStrChips: aOut = &iChipNames; return iChip;
    default: aOut = NULL; return -1;
        }
    }

void CRealModel::ReloadRoots()
    {
    LoadHome();
    if (iState[EFeedExplore] != ELoadNone) Busy(EFeedExplore, iSvc->Explore());
    }

// ------------------------------------------------------------------ service results
void CRealModel::HomeReady(TInt aReq, const yt::Home& aHome, TBool aMore)
    {
    if (aMore)
        {
        if (aReq != iMoreReq) return;
        iMoreReq = 0;
        RPointerArray<CUiShelf> add;
        CleanupStack::PushL(TCleanupItem(ResetShelves, &add));
        TRAPD(err, ShelvesL(aHome.shelves, add, NULL));
        for (TInt i = 0; i < add.Count(); i++)
            if (iShelves[EFeedHome].Append(add[i]) != KErrNone) delete add[i];
        add.Reset();
        CleanupStack::PopAndDestroy();
        iHomeCont = aHome.cont;
        if (err != KErrNone) LogF("home more: %d", err);
        Notify(EChgFeed, EFeedHome);
        return;
        }
    if (aReq != iReq[EFeedHome]) return;
    if (iSvc->Settings().iLastOffline) { iSvc->Settings().iLastOffline = EFalse; iSvc->Settings().Save(); }
    iHomeCont = aHome.cont;
    if (aHome.chips.size() && iChipNames.Count() == 0)
        {
        for (size_t i = 0; i < aHome.chips.size(); i++)
            {
            HBufC* n = NULL;
            TRAP_IGNORE(n = UiFromUtf8L(aHome.chips[i].title.c_str()));
            HBufC8* p = tc::Ptr8(aHome.chips[i].params).Alloc();
            if (!n || !p || iChipNames.Append(n) != KErrNone) { delete n; delete p; break; }
            if (iChipParams.Append(p) != KErrNone) { delete p; delete iChipNames[iChipNames.Count() - 1]; iChipNames.Remove(iChipNames.Count() - 1); break; }
            }
        }
    RPointerArray<CUiShelf> sh;
    CleanupStack::PushL(TCleanupItem(ResetShelves, &sh));
    TRAPD(err, ShelvesL(aHome.shelves, sh, NULL));
    if (err == KErrNone && sh.Count()) { SetFeed(EFeedHome, sh, ELoadOk); iHomeRetries = 0; }
    CleanupStack::PopAndDestroy();
    if (err != KErrNone || iState[EFeedHome] != ELoadOk)
        SetFeedError(EFeedHome, _L("Could not load: "), err != KErrNone ? _L("out of memory") : _L("nothing found"));
    }

void CRealModel::ExploreReady(TInt aReq, const yt::Vec<yt::Shelf>& aShelves)
    {
    if (aReq != iReq[EFeedExplore]) return;
    RPointerArray<CUiShelf> sh;
    CleanupStack::PushL(TCleanupItem(ResetShelves, &sh));
    TRAPD(err, ShelvesL(aShelves, sh, NULL));
    if (err == KErrNone && sh.Count()) SetFeed(EFeedExplore, sh, ELoadOk);
    CleanupStack::PopAndDestroy();
    if (iState[EFeedExplore] != ELoadOk)
        SetFeedError(EFeedExplore, _L("Could not load: "), err != KErrNone ? _L("out of memory") : _L("nothing found"));
    }

void CRealModel::SearchReady(TInt aReq, const yt::Vec<yt::Item>& aItems, const yt::Str& aCont, TBool aMore)
    {
    if (aMore ? aReq != iMoreReq : aReq != iReq[EFeedSearch]) return;
    if (aMore) iMoreReq = 0;
    iSearchCont = aCont;
    CUiShelf* sh = NULL;
    if (aMore && iShelves[EFeedSearch].Count()) sh = iShelves[EFeedSearch][0];
    TInt err = KErrNone;
    if (!sh)
        {
        TRAP(err, sh = CUiShelf::NewL("", EShelfList));
        if (sh && iShelves[EFeedSearch].Append(sh) != KErrNone) { delete sh; sh = NULL; }
        }
    if (sh)
        for (size_t i = 0; i < aItems.size(); i++)
            {
            CUiItem* it = NULL;
            TRAP(err, it = ItemL(aItems[i]));
            if (!it) continue;
            if (sh->iItems.Append(it) != KErrNone) { delete it; break; }
            }
    iReq[EFeedSearch] = 0;
    if (!sh || sh->iItems.Count() == 0) { SetFeedError(EFeedSearch, KNullDesC, _L("No results.")); return; }
    iState[EFeedSearch] = ELoadOk;
    Notify(EChgFeed, EFeedSearch);
    }

void CRealModel::SuggestReady(TInt aReq, const yt::Vec<yt::Str>& aTexts)
    {
    if (aReq != iSuggestReq || !iQuery) return;
    iSuggest.ResetAndDestroy();
    for (size_t i = 0; i < aTexts.size() && iSuggest.Count() < 4; i++)
        {
        HBufC* t = NULL;
        TRAP_IGNORE(t = tc::ToUtf16L(aTexts[i]));
        if (!t) break;
        if (t->CompareF(*iQuery) == 0 || iSuggest.Append(t) != KErrNone) delete t;
        }
    Notify(EChgFeed, EFeedSearch);
    }

void CRealModel::PageReady(TInt aReq, TReqKind aKind, const yt::Page& aPage)
    {
    if (aKind == EReqComments && iCommentsReq && aReq == iCommentsReq)
        {
        iCommentsReq = 0;
        TRAPD(cerr, CommentsReadyL(aPage));
        if (cerr != KErrNone)
            {
            iComments.ResetAndDestroy();
            iCommentsState = ELoadError;
            }
        WatchInfo();
        return;
        }
    TInt feed = aKind == EReqRelated ? EFeedRelated : EFeedDetail;
    if (aReq != iReq[feed]) return;
    RPointerArray<CUiShelf> sh;
    CleanupStack::PushL(TCleanupItem(ResetShelves, &sh));
    // album tracks come without their own art: use the album's
    TRAPD(err, ShelvesL(aPage.shelves, sh, aPage.thumb.empty() ? NULL : &aPage.thumb));
    if (feed == EFeedDetail)
        {
        // the song list's next page (long playlists, Liked music)
        iDetailCont = yt::Str();
        iDetailContNew = EFalse;
        for (size_t i = 0; i < aPage.shelves.size(); i++)
            if (aPage.shelves[i].list && !aPage.shelves[i].cont.empty())
                {
                iDetailCont = aPage.shelves[i].cont;
                iDetailContNew = aPage.shelves[i].contNew;
                break;
                }
        LogF("detail page: %d shelves, more %d (new form %d)", (TInt)aPage.shelves.size(), iDetailCont.empty() ? 0 : 1, iDetailContNew);
        }
    if (err == KErrNone && (sh.Count() || feed == EFeedRelated)) SetFeed(feed, sh, ELoadOk);
    CleanupStack::PopAndDestroy();
    if (iState[feed] != ELoadOk)
        SetFeedError(feed, err != KErrNone ? _L("Could not load: out of memory") : _L("Nothing to show here."), KNullDesC);
    }

void CRealModel::PageMoreReady(TInt aReq, const yt::Vec<yt::Item>& aItems, const yt::Str& aCont, TBool aNew)
    {
    if (aReq != iDetailMoreReq) return;
    iDetailMoreReq = 0;
    iDetailCont = aCont;
    iDetailContNew = aNew;
    // the songs go to the page's biggest list shelf (the playlist's songs)
    CUiShelf* sh = NULL;
    RPointerArray<CUiShelf>& all = iShelves[EFeedDetail];
    for (TInt i = 0; i < all.Count(); i++)
        if (all[i]->iStyle == EShelfList && (!sh || all[i]->iItems.Count() > sh->iItems.Count())) sh = all[i];
    TInt added = 0;
    if (sh)
        for (size_t i = 0; i < aItems.size(); i++)
            {
            CUiItem* it = NULL;
            TRAPD(err, it = ItemL(aItems[i]));
            if (err != KErrNone) break;
            if (!it) continue;
            if (sh->iItems.Append(it) != KErrNone) { delete it; iDetailCont = yt::Str(); break; }
            added++;
            }
    else iDetailCont = yt::Str();
    if (added == 0) iDetailCont = yt::Str();     // never loop on empty pages
    LogF("detail more: +%d songs, %d in all, more %d", added, sh ? sh->iItems.Count() : 0, iDetailCont.empty() ? 0 : 1);
    Notify(EChgFeed, EFeedDetail);
    }

void CRealModel::QueueReady(TInt aReq, const yt::Vec<yt::Item>& aItems)
    {
    if (aReq != iNextReq) return;
    iNextReq = 0;
    if (iNextMode == ENextVideo) { TRAP_IGNORE(SetVideoNextL(aItems)); WatchInfo(); return; }
    RQItemArray q;
    for (size_t i = 0; i < aItems.size(); i++)
        {
        if (aItems[i].kind != yt::KSong && aItems[i].kind != yt::KVideo) continue;
        TQItem t;
        CService::ToQItem(aItems[i], t);
        if (q.Append(t) != KErrNone) break;
        }
    TInt err = KErrNone;
    if (iNextMode == ENextRadio)
        {
        const TQItem* cur = iPlayer->Current();
        if (cur && cur->iId == iNextFor) { TRAP(err, iPlayer->SetQueueTailL(q)); }
        }
    else if (iNextMode == ENextAppend)
        {
        TInt n = 0;
        TRAP(err, n = iPlayer->AppendItemsL(q));
        LogF("autoplay: %d songs added", n);
        }
    else if (q.Count())
        {
        TRAP(err, iPlayer->PlayQueueL(q, 0));
        }
    else
        Toast(_L("Could not load: empty"));
    q.Close();
    if (err != KErrNone) LogF("queue answer: %d", err);
    SyncPlayer(EFalse);
    }

void CRealModel::LyricsReady(TInt aReq, TBool aFound, const yt::Lyrics& aLyrics)
    {
    if (aReq != iLyricsReq) return;
    iLyricsReq = 0;
    delete iLyrics;
    iLyrics = NULL;
    iLyricsState = ELoadOk;
    if (aFound)
        {
        CUiLyrics* l = new CUiLyrics;
        if (l)
            {
            l->iSynced = aLyrics.synced;
            TRAPD(err, for (size_t i = 0; i < aLyrics.lines.size(); i++)
                           l->AppendL((TInt)aLyrics.lines[i].ms, aLyrics.lines[i].text.c_str()));
            if (err != KErrNone) { delete l; l = NULL; iLyricsState = ELoadError; }
            }
        iLyrics = l;
        }
    Notify(EChgLyrics);
    }

void CRealModel::LibraryReady(TInt aReq, TLibraryKind aKind, const yt::Vec<yt::Shelf>& aShelves, const yt::Str& /*aCont*/)
    {
    if (aReq != iLibReq) return;
    iLibReq = 0;
    if (aKind == ELibPlaylists)
        {
        iYtPlaylists.clear();
        for (size_t s = 0; s < aShelves.size(); s++)
            for (size_t i = 0; i < aShelves[s].items.size(); i++)
                if (aShelves[s].items[i].kind == yt::KPlaylist && !aShelves[s].items[i].id.empty())
                    iYtPlaylists.push_back(aShelves[s].items[i]);
        iHavePlaylists = ETrue;
        }
    if (iLibChoose)
        {
        iLibChoose = EFalse;
        if (!iDefer->IsActive()) iDefer->CallBack();            // the chooser is a modal dialog: not inside a net callback
        return;
        }
    RPointerArray<CUiItem> items;
    CleanupStack::PushL(TCleanupItem(ResetItems, &items));
    for (size_t s = 0; s < aShelves.size(); s++)
        for (size_t i = 0; i < aShelves[s].items.size(); i++)
            {
            CUiItem* it = NULL;
            TRAPD(err, it = ItemL(aShelves[s].items[i]));
            if (it && items.Append(it) != KErrNone) delete it;
            }
    TInt key = aKind == ELibPlaylists ? EKeyYtPlaylists : aKind == ELibAlbums ? EKeyYtAlbums :
               aKind == ELibArtists ? EKeyYtArtists : aKind == ELibHistoryYt ? EKeyYtHistory : EKeyYtSongs;
    const TDesC& title = aKind == ELibPlaylists ? _L("Your playlists") : aKind == ELibAlbums ? _L("Watch later") :
                         aKind == ELibArtists ? _L("Channels") : aKind == ELibHistoryYt ? _L("History") :
                         _L("Liked videos");
    if (iHost) TRAP_IGNORE(iHost->HostListL(title, _L("Nothing here on your account yet."), items, key, EFalse));
    CleanupStack::PopAndDestroy();
    }

void CRealModel::AccountReady(TInt aReq, TBool aSignedIn, const yt::Account& aAccount)
    {
    if (aReq != iAccountReq) return;
    iAccountReq = 0;
    iHavePlaylists = EFalse;
    if (aSignedIn)
        {
        if (!iAuthQuiet)
            {
            HBufC* n = NULL;
            TRAP_IGNORE(n = tc::ToUtf16L(aAccount.name.empty() ? aAccount.handle : aAccount.name));
            TBuf<96> t(_L("Signed in as "));
            if (n) t.Append(n->Left(80));
            delete n;
            Toast(t);
            ReloadRoots();
            }
        }
    else
        Toast(_L("The sign-in cookie is not valid any more"));
    Notify(EChgLibrary);
    }

void CRealModel::ActionDone(TInt /*aReq*/, TReqKind aKind, TBool aOk, const yt::Str& /*aExtra*/)
    {
    if (aKind == EReqRate)
        {
        if (!aOk) Toast(_L("Not saved on the account"));
        }
    else if (aKind == EReqPlaylistAdd)
        {
        TBuf<48> t;
        if (aOk && iAddCount > 1) t.Format(_L("Added %d videos to the playlist"), iAddCount);
        else t.Copy(aOk ? _L("Added to the playlist") : _L("Not added to the playlist"));
        Toast(t);
        }
    else if (aKind == EReqSubscribe)
        {
        if (!aOk) SubscribeDone(EFalse);
        }
    else if (aKind == EReqPlaylistCreate)
        {
        iHavePlaylists = EFalse;
        Toast(aOk ? _L("Playlist made") : _L("Could not make the playlist"));
        }
    }

void CRealModel::ServiceError(TInt aReq, TReqKind aKind, const TDesC& aMsg)
    {
    TBool offline = iSvc->Hub().Net().Offline();
    if (!offline) LogF("service error kind %d", aKind);
    if (iCommentsReq && aReq == iCommentsReq)
        {
        iCommentsReq = 0;
        iCommentsState = ELoadError;
        TPtrC why(offline ? TPtrC(_L("Offline: no network")) : TPtrC(aMsg));
        HBufC* m = why.Alloc();
        if (m) { delete iCommentsMsg; iCommentsMsg = m; }
        WatchInfo();
        return;
        }
    for (TInt f = 0; f < EFeedCount; f++)
        if (iReq[f] == aReq)
            {
            if (offline)
                {
                SetFeedError(f, _L("Offline: no network. "), _L("Your downloaded videos are in the You tab."));
                WentOffline();
                }
            else SetFeedError(f, f == EFeedSearch ? _L("Search failed: ") : _L("Could not load: "), aMsg);
            // Home tries again by itself a few times (the network is often still starting)
            if (f == EFeedHome && iHomeRetries < 3) iHomeRetryIn = 8 * (iHomeRetries + 1);
            return;
            }
    TBuf<128> t;
    if (aReq == iDetailMoreReq)
        {
        iDetailMoreReq = 0;
        iDetailCont = yt::Str();          // show what came; no retry loop
        Notify(EChgFeed, EFeedDetail);
        t.Copy(_L("Could not load more: "));
        }
    else if (aReq == iMoreReq)
        {
        iMoreReq = 0;
        Notify(EChgFeed, aKind == EReqSearchMore ? EFeedSearch : EFeedHome);
        t.Copy(_L("Could not load more: "));
        }
    else if (aReq == iLyricsReq)
        {
        iLyricsReq = 0;
        iLyricsState = ELoadError;
        Notify(EChgLyrics);
        return;
        }
    else if (aReq == iNextReq)
        {
        iNextReq = 0;
        if (iNextMode == ENextVideo) { WatchInfo(); return; }   // "Nothing up next"
        if (iNextMode != ENextPlay) return;       // radio / autoplay: quietly
        t.Copy(_L("Could not load: "));
        }
    else if (aReq == iLibReq)
        {
        iLibReq = 0;
        iLibChoose = EFalse;
        t.Copy(_L("Could not load: "));
        }
    else if (aReq == iAccountReq)
        {
        iAccountReq = 0;
        if (iAuthQuiet) return;                   // offline at start: stay signed in, try later
        t.Copy(_L("Sign-in: "));
        }
    else if (aKind == EReqRate) t.Copy(_L("Not saved on the account: "));
    else if (aKind == EReqSubscribe) { SubscribeDone(EFalse); return; }
    else if (aKind == EReqPlaylistAdd) t.Copy(_L("Not added: "));
    else if (aKind == EReqPlaylistCreate) t.Copy(_L("Could not make it: "));
    else return;                                  // suggestions etc.
    if (offline) { Toast(_L("Offline: no network")); return; }   // one short line, no details
    t.Append(aMsg.Left(t.MaxLength() - t.Length()));
    Toast(t);
    }

// ------------------------------------------------------------------ player
TInt CRealModel::PlayState()
    {
    if (!iCurrent) return EUiStopped;
    switch (iPlayer->State())
        {
        case EPlayLoading: return EUiLoading;
        case EPlayPlaying: return EUiPlaying;
        case EPlayPaused: return EUiPaused;
        case EPlayError: return EUiError;
        default: return EUiStopped;
        }
    }

// mirror the player's queue / current song as CUiItems; notifies when they changed
void CRealModel::SyncPlayer(TBool aForce)
    {
    const CQueue& q = iPlayer->Queue();
    TBool same = !aForce && q.Count() == iQueue.Count();
    for (TInt i = 0; same && i < q.Count(); i++)
        if (!SameId(*iQueue[i]->iId, q.At(i).iId)) same = EFalse;
    TInt what = 0;
    if (!same)
        {
        RPointerArray<CUiItem> nq;
        TRAPD(err, for (TInt i = 0; i < q.Count(); i++)
                       {
                       CUiItem* it = ItemL(q.At(i));
                       if (nq.Append(it) != KErrNone) { delete it; User::Leave(KErrNoMemory); }
                       });
        if (err == KErrNone)
            {
            iQueue.ResetAndDestroy();
            for (TInt i = 0; i < nq.Count(); i++)
                if (iQueue.Append(nq[i]) != KErrNone) delete nq[i];   // ResetAndDestroy freed the array: Append can fail
            nq.Close();
            }
        else nq.ResetAndDestroy();
        what |= EChgQueue;
        }
    const TQItem* cur = q.Current();
    if (!cur)
        {
        if (iCurrent) { delete iCurrent; iCurrent = NULL; what |= EChgPlayer; }
        }
    else if (aForce || !iCurrent || !SameId(*iCurrent->iId, cur->iId))
        {
        CUiItem* c = NULL;
        TRAPD(err, c = ItemL(*cur));
        if (c)
            {
            delete iCurrent;
            iCurrent = c;
            what |= EChgPlayer | EChgLyrics;
            }
        }
    if (what) Notify(what);
    }

void CRealModel::ScrobbleTick()
    {
    if (!iSvc->HasScrobbler()) return;
    TInt pos = iPlayer->PositionMs();
    iSvc->Scrobbler().Tick(iPlayer->Current(), iPlayer->State() == EPlayPlaying, pos, iPlayer->DurationMs());
    }

void CRealModel::PlayerStateChanged(TPlayerState aState)
    {
    if (aState == EPlayPaused) SaveResume();
    ScrobbleTick();
    Notify(EChgPlayer);
    }

void CRealModel::PlayerPosition(TInt aPosMs, TInt /*aDurMs*/, TInt /*aAvailMs*/)
    {
    TInt sec = aPosMs / 1000;
    if (sec == iLastSec) return;
    iLastSec = sec;
    if (sec % 15 == 0) SaveResume();
    ScrobbleTick();
    if (iFg) Notify(EChgPosition);       // nothing to draw with the app in the background
    }

void CRealModel::PlayerTrackEnded(const TQItem& /*aItem*/) {}

void CRealModel::PlayerError(TInt aCode, const TDesC& /*aMsg*/)
    {
    LogF("player error %d", aCode);
    Notify(EChgPlayer);
    }

void CRealModel::PlayerTrackChanged(TInt /*aIndex*/, const TQItem& /*aItem*/)
    {
    iLastSec = -1;
    delete iLyrics;
    iLyrics = NULL;
    iLyricsState = ELoadNone;
    iLyricsFor.Zero();
    if (iLyricsReq) { iSvc->Cancel(iLyricsReq); iLyricsReq = 0; }
    SyncPlayer(EFalse);
    ScrobbleTick();
    Notify(EChgPlayer | EChgLyrics | EChgQueue);
    }

void CRealModel::PlayerChanged()
    {
    SyncPlayer(EFalse);
    if (iFg && iPlayer->State() == EPlayLoading) Notify(EChgPosition);   // buffering %
    }

void CRealModel::PlayerVolumeChanged(TInt aStep)
    {
    CSettings& st = iSvc->Settings();
    if (st.iVolumeStep != aStep) { st.iVolumeStep = aStep; st.Save(); }
    if (!iStarted) return;
    TBuf<32> t;
    t.Format(_L("Volume %d / 10"), aStep);
    Toast(t);
    Notify(EChgPlayer);
    }

void CRealModel::PlayerNeedMore(const TQItem& aLast)
    {
    if (!iSvc->Settings().iAutoplay || iNextReq) return;
    if (aLast.iPath.Length() || iSvc->Hub().Net().Offline()) return;   // phone's own music / offline: no radio
    TBuf8<24> id;
    id.Copy(aLast.iId);
    iNextMode = ENextAppend;
    iNextReq = Max(0, iSvc->Next(id));
    }

void CRealModel::PlayerSleepFired()
    {
    iSleepEnd = TTime(0);
    iSleepAtEnd = EFalse;
    Toast(_L("Sleep timer: paused"));
    Notify(EChgPlayer);
    }

TInt CRealModel::Lyrics(const CUiLyrics*& aLyrics)
    {
    aLyrics = iLyrics;
    const TQItem* cur = iPlayer->Current();
    if (!cur) return ELoadNone;
    if (iLyricsFor != cur->iId)
        {
        // on demand: the first time a player tab wants them for this song
        iLyricsFor = cur->iId;
        delete iLyrics;
        iLyrics = NULL;
        aLyrics = NULL;
        // RetroTube: the text tab shows the video's description
        TBuf8<24> vid;
        vid.Copy(cur->iId);
        iLyricsReq = iSvc->Description(vid);
        iLyricsState = iLyricsReq > 0 ? ELoadBusy : ELoadError;
        }
    return iLyricsState;
    }

TBool CRealModel::Liked(const CUiItem& aItem)
    {
    TBuf<24> id;
    tc::ToUtf16(*aItem.iId, id);
    return iSvc->Library().IsLiked(id);
    }

// ------------------------------------------------------------------ play
void CRealModel::PlayItemsL(const RPointerArray<CUiItem>& aItems, TInt aIndex, TBool aShuffle)
    {
    // a YouTube video: watch it (the item menu has Listen for the audio player)
    if (!aShuffle && aIndex >= 0 && aIndex < aItems.Count() && aItems[aIndex]->iKind == EKindVideo &&
        !yt::IsLocalId(tc::Str8(*aItems[aIndex]->iId)))
        {
        PlayVideoL(aItems, aIndex);
        return;
        }
    TInt page = iHost ? iHost->HostPageType() : EPageList;
    TBool list = aItems.Count() > 1 && (page == EPageList || page == EPageDetail || aShuffle);
    if (!list)
        {
        if (aIndex >= 0 && aIndex < aItems.Count() && aItems[aIndex]->IsTrack()) PlayRadioL(*aItems[aIndex]);
        return;
        }
    RQItemArray q;
    CleanupClosePushL(q);
    TInt start = 0;
    for (TInt i = 0; i < aItems.Count(); i++)
        {
        if (!aItems[i]->IsTrack()) continue;
        if (i == aIndex) start = q.Count();
        TQItem t;
        ToQ(*aItems[i], t);
        q.AppendL(t);
        }
    if (aShuffle)
        {
        TInt64 seed = User::TickCount();
        for (TInt i = q.Count() - 1; i > 0; i--)
            {
            TInt j = Math::Rand(seed) % (i + 1);
            TQItem t = q[i]; q[i] = q[j]; q[j] = t;
            }
        start = 0;
        }
    if (q.Count()) iPlayer->PlayQueueL(q, start);
    CleanupStack::PopAndDestroy(&q);
    SyncPlayer(EFalse);
    }

// a single song: play it now, its radio fills the queue (pys60 play_radio)
void CRealModel::PlayRadioL(const CUiItem& aItem)
    {
    RQItemArray q;
    CleanupClosePushL(q);
    TQItem t;
    ToQ(aItem, t);
    q.AppendL(t);
    iPlayer->PlayQueueL(q, 0);
    CleanupStack::PopAndDestroy(&q);
    SyncPlayer(EFalse);
    if (t.iPath.Length()) return;           // a file on the phone has no radio
    iNextFor = t.iId;
    iNextMode = ENextRadio;
    iNextReq = Max(0, iSvc->Next(*aItem.iId));
    }

void CRealModel::PlayPlaylist(const CUiItem& aItem)
    {
    if (!aItem.iPlid) return;
    TBuf<96> t(_L("Loading "));
    t.Append(aItem.iTitle->Left(80));
    Toast(t);
    iNextMode = ENextPlay;
    iNextReq = Max(0, iSvc->Next(KNullDesC8, *aItem.iPlid));
    }

void CRealModel::ToggleLike(const CUiItem& aItem)
    {
    if (aItem.iId->Length() == 0) return;
    TQItem q;
    ToQ(aItem, q);
    TBool on = EFalse;
    TRAPD(err, on = iSvc->Library().ToggleLikeL(q));
    if (err != KErrNone) return;
    Toast(on ? _L("Liked") : _L("Like removed"));
    if (iSvc->SignedIn() && !q.iPath.Length())
        iSvc->Rate(*aItem.iId, on ? ERateLike : ERateNone);
    Notify(EChgPlayer | EChgLibrary);
    }

void CRealModel::Dislike(const CUiItem& aItem)
    {
    TBuf<24> id;
    tc::ToUtf16(*aItem.iId, id);
    if (iSvc->Library().IsLiked(id)) iSvc->Library().RemoveLike(id);
    if (iSvc->SignedIn() && !yt::IsLocalId(tc::Str8(*aItem.iId))) iSvc->Rate(*aItem.iId, ERateDislike);
    Toast(_L("Skipped"));
    iPlayer->Next();
    Notify(EChgPlayer | EChgLibrary);
    }

void CRealModel::Command(TInt aCmd, const CUiItem* aItem, TInt aArg)
    {
    CSettings& st = iSvc->Settings();
    switch (aCmd)
        {
    case ECmdToggle: if (iPlayer->Current()) iPlayer->Toggle(); break;
    case ECmdNext: iPlayer->Next(); break;
    case ECmdPrev: iPlayer->Prev(); break;
    case ECmdSeekMs: iPlayer->Seek(aArg); break;
    case ECmdJump: iPlayer->Jump(aArg); break;
    case ECmdLike: if (aItem) ToggleLike(*aItem); break;
    case ECmdDislike: if (aItem) Dislike(*aItem); break;
    case ECmdShuffle:
        {
        TBool on = !iPlayer->Queue().Shuffle();
        TRAP_IGNORE(iPlayer->SetShuffleL(on));
        st.iShuffle = on;
        st.Save();
        Toast(on ? _L("Shuffle on") : _L("Shuffle off"));
        SyncPlayer(EFalse);
        Notify(EChgPlayer | EChgQueue);
        break;
        }
    case ECmdRepeat:
        {
        TInt r = iPlayer->CycleRepeat();
        st.iRepeat = r;
        st.Save();
        Toast(r == ERepeatOne ? _L("Repeat one") : r == ERepeatAll ? _L("Repeat all") : _L("Repeat off"));
        Notify(EChgPlayer | EChgQueue);
        break;
        }
    case ECmdVolume: iPlayer->SetVolumeStep(aArg > 0 ? 1 : -1); break;
    case ECmdItemMenu:
        if (aItem)
            {
            CUiItem* c = NULL;        // a copy: a feed may change under the dialog
            TRAPD(err, c = aItem->CloneL(); CleanupStack::PushL(c); ItemMenuL(*c); CleanupStack::PopAndDestroy(c));
            if (err != KErrNone) LogF("item menu: %d", err);
            }
        break;
    case ECmdQueueMenu: TRAP_IGNORE(QueueMenuL(aArg)); break;
    case ECmdPlayerMenu: TRAP_IGNORE(PlayerMenuL()); break;
    default: break;
        }
    }

TInt CRealModel::Setting(TInt aKey)
    {
    CSettings& st = iSvc->Settings();
    switch (aKey)
        {
        case ESetRomanize: return st.iRomanize;
        case ESetAutoplay: return st.iAutoplay;
        case ESetHighQuality: return st.iHighQuality;
        case ESetSortLiked: return st.iSortLiked;
        case ESetSortOther: return st.iSortOther;
        default: return 0;
        }
    }

void CRealModel::SetSetting(TInt aKey, TInt aValue)
    {
    CSettings& st = iSvc->Settings();
    switch (aKey)
        {
    case ESetRomanize:
        st.iRomanize = aValue != 0;
        UiSetRomanize(st.iRomanize);
        SyncPlayer(ETrue);
        ReloadRoots();
        break;
    case ESetAutoplay:
        st.iAutoplay = aValue != 0;
        iPlayer->SetAutoplay(st.iAutoplay);
        break;
    case ESetHighQuality:
        st.iHighQuality = aValue != 0;
        break;
    case ESetSortLiked:
    case ESetSortOther:
        if (aKey == ESetSortLiked) st.iSortLiked = aValue; else st.iSortOther = aValue;
        st.Save();
        return;                          // nothing else shows it
    default:
        return;
        }
    st.Save();
    Notify(EChgLibrary);
    }

// ------------------------------------------------------------------ dialogs
TInt CRealModel::Choose(const TDesC& aTitle, const MDesCArray& aOptions)
    {
    TInt idx = -1;
    TInt ok = 0;
    TRAPD(err,
        CAknListQueryDialog* dlg = new (ELeave) CAknListQueryDialog(&idx);
        dlg->PrepareLC(R_RYTMN_LIST_QUERY);
        dlg->SetItemTextArray(const_cast<MDesCArray*>(&aOptions));
        dlg->SetOwnershipType(ELbmDoesNotOwnItemArray);
        CAknPopupHeadingPane* head = dlg->QueryHeading();
        if (head) head->SetTextL(aTitle.Left(60));
        ok = dlg->RunLD());
    if (err != KErrNone) LogF("choose: %d", err);
    return err == KErrNone && ok ? idx : -1;
    }

TBool CRealModel::QueryText(const TDesC& aPrompt, TDes& aText)
    {
    TInt ok = 0;
    TRAPD(err,
        CAknTextQueryDialog* dlg = CAknTextQueryDialog::NewL(aText);
        dlg->SetMaxLength(Min(128, aText.MaxLength()));    // never let the user type past the descriptor
        dlg->PrepareLC(R_RYTMN_QUERY);
        dlg->SetPromptL(aPrompt);
        ok = dlg->RunLD());
    return err == KErrNone && ok;
    }

// ------------------------------------------------------------------ menus
void CRealModel::DlLabel(const CUiItem& aItem, TDes& aOut)
    {
    TBuf<24> id;
    tc::ToUtf16(*aItem.iId, id);
    if (!iPlayer->IsDownload(id)) { aOut.Copy(_L("Download")); return; }
    TDownloadState s = iPlayer->DownloadState(id);
    aOut.Copy(s == EDlsQueued || s == EDlsLoading ? _L("Cancel download") : _L("Remove download"));
    }

TInt CRealModel::DownloadMark(const CUiItem& aItem)
    {
    if (!aItem.IsTrack() || aItem.iId->Length() == 0 || aItem.iId->Length() > 24) return 0;
    TBuf<24> id;
    tc::ToUtf16(*aItem.iId, id);
    if (!iPlayer->IsDownload(id)) return 0;
    return iPlayer->DownloadState(id) == EDlsDone ? 2 : 1;
    }

void CRealModel::Bulk(TInt aOp, const RPointerArray<CUiItem>& aItems)
    {
    TRAPD(err, BulkL(aOp, aItems));
    if (err != KErrNone) { LogF("bulk %d: %d", aOp, err); Toast(_L("Something went wrong")); }
    }

void CRealModel::BulkL(TInt aOp, const RPointerArray<CUiItem>& aItems)
    {
    TInt n = 0, skipped = 0;
    TBuf<160> t;
    switch (aOp)
        {
    case EBulkDownload:
        {
        for (TInt i = 0; i < aItems.Count(); i++)
            {
            if (!aItems[i]->IsTrack()) continue;
            TQItem q;
            ToQ(*aItems[i], q);
            // files on the phone and songs already saved / queued stay as they are
            if (q.iPath.Length() || yt::IsLocalId(tc::Str8(*aItems[i]->iId)) || iPlayer->IsDownload(q.iId)) { skipped++; continue; }
            iPlayer->Download(q);
            n++;
            }
        CSettings& st = iSvc->Settings();
        if (n == 0) t.Copy(skipped ? _L("Already on the phone") : _L("Nothing to download"));
        else
            {
            TBuf<100> where;
            if (st.iDownloadDir.Length()) { where.Copy(_L("to ")); where.Append(st.iDownloadDir.Left(90)); }
            else where.Copy(_L("to app storage"));
            if (n == 1) t.Format(_L("Downloading 1 video %S"), &where);
            else t.Format(_L("Downloading %d videos %S"), n, &where);
            }
        LogF("bulk download: %d started, %d skipped", n, skipped);
        Toast(t);
        if (iHost && iHost->HostPageKey() == EKeyDownloads) TRAP_IGNORE(OpenListL(EKeyDownloads, ETrue));
        Notify(EChgLibrary);
        break;
        }
    case EBulkQueue:
        {
        for (TInt i = 0; i < aItems.Count(); i++)
            {
            if (!aItems[i]->IsTrack()) continue;
            TQItem q;
            ToQ(*aItems[i], q);
            iPlayer->AddLastL(q);
            n++;
            }
        if (n == 1) t.Copy(_L("Added 1 video to the queue"));
        else t.Format(_L("Added %d videos to the queue"), n);
        Toast(t);
        SyncPlayer(EFalse);
        Notify(EChgQueue);
        break;
        }
    case EBulkPlaylist:
        {
        if (!iSvc->SignedIn()) { Toast(_L("Sign in (Settings) to add to your playlists")); return; }
        TInt len = 0;
        for (TInt i = 0; i < aItems.Count(); i++)
            if (aItems[i]->IsTrack() && !yt::IsLocalId(tc::Str8(*aItems[i]->iId))) len += aItems[i]->iId->Length() + 1;
        if (len == 0) { Toast(_L("Files on the phone cannot go to a playlist")); return; }
        HBufC8* ids = HBufC8::NewL(len);
        TPtr8 p = ids->Des();
        for (TInt i = 0; i < aItems.Count(); i++)
            {
            if (!aItems[i]->IsTrack() || yt::IsLocalId(tc::Str8(*aItems[i]->iId))) continue;
            if (p.Length()) p.Append(',');
            p.Append(*aItems[i]->iId);
            n++;
            }
        delete iAddVid;
        iAddVid = ids;
        iAddCount = n;
        if (iHavePlaylists) { ChoosePlaylistL(); return; }
        Toast(_L("Loading your playlists"));
        iLibChoose = ETrue;
        iLibReq = Max(0, iSvc->Library(ELibPlaylists));
        break;
        }
    default:
        break;
        }
    }

void CRealModel::ToggleDownload(const CUiItem& aItem)
    {
    TQItem q;
    ToQ(aItem, q);
    if (q.iPath.Length()) { Toast(_L("This video is already on the phone")); return; }
    if (iPlayer->IsDownload(q.iId))
        {
        iPlayer->RemoveDownload(q.iId);
        Toast(_L("Download removed"));
        }
    else
        {
        iPlayer->Download(q);
        Toast(iPlayer->IsSaved(q.iId) ? _L("Saved for offline") : _L("Downloading"));
        }
    if (iHost && iHost->HostPageKey() == EKeyDownloads) TRAP_IGNORE(OpenListL(EKeyDownloads, ETrue));
    Notify(EChgLibrary);
    }

void CRealModel::ItemMenuL(const CUiItem& aIt)
    {
    if (aIt.iKind == EKindText) return;
    if (aIt.iKind == EKindVideo) { VideoItemMenuL(aIt); return; }
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(8);
    CleanupStack::PushL(o);
    if (!aIt.IsTrack())
        {
        if (aIt.iPlid)
            {
            o->AppendL(_L("Play"));
            o->AppendL(_L("Open"));
            TInt i = Choose(*aIt.iTitle, *o);
            if (i == 0) PlayPlaylist(aIt);
            else if (i == 1 && iHost) iHost->HostOpenL(EPageDetail, &aIt);
            }
        else if (iHost && aIt.iId->Length())
            iHost->HostOpenL(EPageDetail, &aIt);
        CleanupStack::PopAndDestroy(o);
        return;
        }
    TBool liked = Liked(aIt);
    TBuf<32> dl;
    DlLabel(aIt, dl);
    o->AppendL(_L("Play now"));
    o->AppendL(_L("Play next"));
    o->AppendL(_L("Add to queue"));
    o->AppendL(_L("Watch the video"));
    o->AppendL(liked ? _L("Remove like") : _L("Like"));
    o->AppendL(_L("Add to playlist..."));
    o->AppendL(dl);
    TInt i = Choose(*aIt.iTitle, *o);
    CleanupStack::PopAndDestroy(o);
    TQItem q;
    ToQ(aIt, q);
    switch (i)
        {
    case 0:
        {
        RQItemArray a;
        CleanupClosePushL(a);
        a.AppendL(q);
        iPlayer->PlayQueueL(a, 0);
        CleanupStack::PopAndDestroy(&a);
        break;
        }
    case 1: iPlayer->AddNextL(q); Toast(_L("Plays next")); break;
    case 2: iPlayer->AddLastL(q); Toast(_L("Added to the queue")); break;
    case 3: WatchOneL(aIt, 0); break;
    case 4: ToggleLike(aIt); break;
    case 5: AddToPlaylistL(aIt); break;
    case 6: ToggleDownload(aIt); break;
    default: break;
        }
    SyncPlayer(EFalse);
    }

void CRealModel::QueueMenuL(TInt aI)
    {
    const CQueue& q = iPlayer->Queue();
    if (aI < 0 || aI >= q.Count()) return;
    TBool cur = aI == q.Index();
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(6);
    CleanupStack::PushL(o);
    if (!cur) { o->AppendL(_L("Play now")); o->AppendL(_L("Play next")); }
    o->AppendL(_L("Move up"));
    o->AppendL(_L("Move down"));
    if (!cur) o->AppendL(_L("Remove from queue"));
    TBuf<128> title(q.At(aI).iTitle);
    TInt k = Choose(title, *o);
    CleanupStack::PopAndDestroy(o);
    if (k < 0) return;
    if (cur) k += 2;
    switch (k)
        {
    case 0: iPlayer->Jump(aI); break;
    case 1:
        {
        TInt i = aI;
        while (i < iPlayer->Queue().Index()) { iPlayer->MoveAt(i, 1); i++; }
        while (i > iPlayer->Queue().Index() + 1) { iPlayer->MoveAt(i, -1); i--; }
        break;
        }
    case 2: iPlayer->MoveAt(aI, -1); break;
    case 3: iPlayer->MoveAt(aI, 1); break;
    case 4: iPlayer->RemoveAt(aI); break;
    default: break;
        }
    SyncPlayer(EFalse);
    Notify(EChgQueue);
    }

void CRealModel::SleepSub(TDes& aOut)
    {
    aOut.Zero();
    if (iSleepAtEnd) { aOut.Copy(_L(" (end of video)")); return; }
    if (iSleepEnd.Int64() == 0) return;
    TTime now;
    now.HomeTime();
    TTimeIntervalMinutes m;
    if (iSleepEnd.MinutesFrom(now, m) != KErrNone) return;
    aOut.Format(_L(" (%d min)"), Max(1, m.Int() + 1));
    }

void CRealModel::SleepMenuL()
    {
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(6);
    CleanupStack::PushL(o);
    o->AppendL(_L("Off"));
    o->AppendL(_L("15 minutes"));
    o->AppendL(_L("30 minutes"));
    o->AppendL(_L("45 minutes"));
    o->AppendL(_L("1 hour"));
    o->AppendL(_L("End of this video"));
    TInt i = Choose(_L("Sleep timer"), *o);
    CleanupStack::PopAndDestroy(o);
    if (i < 0) return;
    iPlayer->SetSleepMinutes(0);
    iPlayer->SetSleepAtEnd(EFalse);
    iSleepEnd = TTime(0);
    iSleepAtEnd = EFalse;
    if (i == 0) Toast(_L("Sleep timer off"));
    else if (i == 5)
        {
        iPlayer->SetSleepAtEnd(ETrue);
        iSleepAtEnd = ETrue;
        Toast(_L("Stops after this video"));
        }
    else
        {
        static const TInt KMins[] = { 15, 30, 45, 60 };
        TInt m = KMins[i - 1];
        iPlayer->SetSleepMinutes(m);
        iSleepEnd.HomeTime();
        iSleepEnd += TTimeIntervalMinutes(m);
        TBuf<32> t;
        t.Format(_L("Stops in %d minutes"), m);
        Toast(t);
        }
    Notify(EChgLibrary);
    }

void CRealModel::PlayerMenuL()
    {
    CSettings& st = iSvc->Settings();
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(6);
    CleanupStack::PushL(o);
    TBuf<48> t(_L("Sleep timer"));
    TBuf<24> sl;
    SleepSub(sl);
    t.Append(sl);
    o->AppendL(t);
    o->AppendL(st.iAutoplay ? _L("Autoplay: on") : _L("Autoplay: off"));
    CUiItem* cur = iCurrent ? iCurrent->CloneL() : NULL;
    CleanupStack::PushL(cur);
    if (cur)
        {
        TBuf<32> dl;
        DlLabel(*cur, dl);
        o->AppendL(_L("Watch the video"));
        o->AppendL(_L("Add to playlist..."));
        o->AppendL(dl);
        }
    TInt i = Choose(_L("Player"), *o);
    switch (i)
        {
    case 0: SleepMenuL(); break;
    case 1:
        SetSetting(ESetAutoplay, !st.iAutoplay);
        Toast(st.iAutoplay ? _L("Autoplay on") : _L("Autoplay off"));
        break;
    case 2: if (cur) WatchOneL(*cur, iPlayer->PositionMs()); break;
    case 3: if (cur) AddToPlaylistL(*cur); break;
    case 4: if (cur) ToggleDownload(*cur); break;
    default: break;
        }
    CleanupStack::PopAndDestroy(2);    // cur, o
    }

void CRealModel::AppMenuL()
    {
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(6);
    CleanupStack::PushL(o);
    o->AppendL(_L("Settings"));
    o->AppendL(_L("Access point..."));
    o->AppendL(_L("Clear the cache"));
    o->AppendL(_L("About"));
    o->AppendL(_L("Exit"));
    TInt i = Choose(_L("RetroTube"), *o);
    CleanupStack::PopAndDestroy(o);
    switch (i)
        {
    case 0: if (iHost) iHost->HostOpenL(EPageSettings, NULL); break;
    case 1: AccessPointL(); break;
    case 2: SettingL(ESkClear); break;
    case 3: SettingL(ESkAbout); break;
    case 4: if (iHost) iHost->HostExit(); break;
    default: break;
        }
    }

// ------------------------------------------------------------------ playlists (account)
void CRealModel::AddToPlaylistL(const CUiItem& aItem)
    {
    if (yt::IsLocalId(tc::Str8(*aItem.iId))) { Toast(_L("Files on the phone cannot go to a playlist")); return; }
    if (!iSvc->SignedIn()) { Toast(_L("Sign in (Settings) to add to your playlists")); return; }
    HBufC8* vid = aItem.iId->AllocL();
    delete iAddVid;
    iAddVid = vid;
    iAddCount = 1;
    if (iHavePlaylists) { ChoosePlaylistL(); return; }
    Toast(_L("Loading your playlists"));
    iLibChoose = ETrue;
    iLibReq = Max(0, iSvc->Library(ELibPlaylists));
    }

TInt CRealModel::DeferCb(TAny* aSelf)
    {
    CRealModel* m = static_cast<CRealModel*>(aSelf);
    TRAPD(err, m->ChoosePlaylistL());
    if (err != KErrNone) LogF("playlist chooser: %d", err);
    return 0;
    }

void CRealModel::ChoosePlaylistL()
    {
    if (!iAddVid) return;
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(8);
    CleanupStack::PushL(o);
    for (size_t i = 0; i < iYtPlaylists.size(); i++)
        {
        TBuf<80> n;
        tc::ToUtf16(iYtPlaylists[i].title, n);
        o->AppendL(n);
        }
    o->AppendL(_L("New playlist..."));
    TInt j = Choose(_L("Add to playlist"), *o);
    CleanupStack::PopAndDestroy(o);
    if (j < 0) return;
    if (j == (TInt)iYtPlaylists.size())
        {
        TBuf<128> name;
        if (!QueryText(_L("Playlist name"), name)) return;
        name.Trim();
        if (name.Length()) iSvc->CreatePlaylist(name, *iAddVid);
        return;
        }
    if (j >= (TInt)iYtPlaylists.size()) return;      // the list changed under the dialog
    const yt::Item& pl = iYtPlaylists[j];
    yt::Str id = pl.plid;
    if (id.empty()) id = pl.id.size() > 2 && pl.id[0] == 'V' && pl.id[1] == 'L' ? pl.id.substr(2) : pl.id;
    iSvc->AddToPlaylist(tc::Ptr8(id), *iAddVid);
    }

// ------------------------------------------------------------------ library
void CRealModel::LocalSub(TDes& aOut)
    {
    if (!iSvc->HasLocal()) { aOut.Copy(_L("Local music not available")); return; }
    TInt n = iSvc->Local().Count();
    if (iSvc->Local().Scanning()) aOut.Copy(_L("Scanning..."));
    else if (n) aOut.Format(_L("%d songs"), n);
    else aOut.Copy(_L("Music files on the phone"));
    }

void CRealModel::DirsSub(TDes& aOut)
    {
    aOut.Zero();
    const RPointerArray<HBufC>& d = iSvc->Settings().iMusicDirs;
    for (TInt i = 0; i < d.Count() && i < 3; i++)
        {
        if (i) aOut.Append(_L(", "));
        TPtrC p(*d[i]);
        if (p.Length() > 1 && p[p.Length() - 1] == '\\') p.Set(p.Left(p.Length() - 1));
        if (aOut.Length() + p.Length() + 8 < aOut.MaxLength()) aOut.Append(p);
        }
    if (d.Count() > 3) aOut.AppendFormat(_L(" +%d"), d.Count() - 3);
    }

// ------------------------------------------------------------------ local music: sub sections
// Hub rows: id "lx:songs|artists|albums|folders|recent|shuffle". A group row: "lx:a:<artist>",
// "lx:b:<album>", "lx:d:<folder>" (UTF-8). Cover / icon in the thumb: "loc:xxxxxxxx" / "ico:N".
struct TLocGroup { HBufC* iName; TInt iCount; TInt iFirst; };

static TInt CmpLocGroup(const TLocGroup& a, const TLocGroup& b) { return a.iName->CompareC(*b.iName); }

static void FreeLocGroups(TAny* aP)
    {
    RArray<TLocGroup>* g = static_cast<RArray<TLocGroup>*>(aP);
    for (TInt i = 0; i < g->Count(); i++) delete (*g)[i].iName;
    g->Close();
    }

// kind 0 artist, 1 album, 2 folder. EFalse = the song has no such tag.
static TBool LocKey(const CLocalSong& s, TInt aKind, TDes& aKey)
    {
    aKey.Zero();
    if (aKind == 0 && s.iArtist) aKey.Copy(s.iArtist->Left(aKey.MaxLength()));
    else if (aKind == 1 && s.iAlbum) aKey.Copy(s.iAlbum->Left(aKey.MaxLength()));
    else if (aKind == 2 && s.iPath)
        {
        TInt sl = s.iPath->LocateReverse('\\');
        if (sl > 0) aKey.Copy(s.iPath->Left(Min(sl + 1, aKey.MaxLength())));
        }
    return aKey.Length() > 0;
    }

static void BuildLocGroupsL(CLocalScan& aLs, TInt aKind, RArray<TLocGroup>& aOut)
    {
    TLinearOrder<TLocGroup> ord(CmpLocGroup);
    TFileName key;
    for (TInt i = 0; i < aLs.Count(); i++)
        {
        if (!LocKey(aLs.At(i), aKind, key)) continue;
        TLocGroup g;
        g.iName = key.AllocL();
        g.iCount = 1;
        g.iFirst = i;
        TInt e = aOut.InsertInOrder(g, ord);
        if (e == KErrAlreadyExists)
            {
            TInt at = aOut.FindInOrder(g, ord);
            if (at >= 0) aOut[at].iCount++;
            delete g.iName;
            }
        else if (e != KErrNone) { delete g.iName; User::Leave(e); }
        }
    }

static const TUint32 KLocColors[] = { 0x2E7D6B, 0x7B4FA3, 0xC4572F, 0x3A6EA5, 0x9C8A2E, 0xA33F5B, 0x4F7F3A };

CUiItem* CRealModel::LocRowL(TInt aKind, const char* aId, const TDesC& aTitle, const TDesC& aSub, const char* aThumb, TUint32 aColor)
    {
    yt::Str t, s;
    tc::ToUtf8(aTitle, t);
    tc::ToUtf8(aSub, s);
    CUiItem* it = CUiItem::NewL(aKind, aId, t.c_str(), NULL, NULL, s.c_str(), aThumb, 0);
    it->iColor = aColor;
    return it;
    }

void CRealModel::LocalHubL(RPointerArray<CUiItem>& aItems)
    {
    if (!iSvc->HasLocal()) return;
    CLocalScan& ls = iSvc->Local();
    TInt n = ls.Count();
    if (n == 0) return;
    RArray<TLocGroup> g;
    CleanupStack::PushL(TCleanupItem(FreeLocGroups, &g));
    TBuf<80> sub;
    CUiItem* it;
#define HUB(id, ttl, sb, ico, col) { it = LocRowL(EKindPlaylist, id, _L(ttl), sb, ico, col); CleanupStack::PushL(it); aItems.AppendL(it); CleanupStack::Pop(it); }
    HUB("lx:shuffle", "Shuffle all", _L("Play everything in random order"), "ico:4", 0x2F9E6E);
    sub.Format(_L("%d songs"), n);
    HUB("lx:songs", "All songs", sub, "ico:0", 0x2E7D6B);
    BuildLocGroupsL(ls, 0, g);
    sub.Format(_L("%d artists"), g.Count());
    HUB("lx:artists", "Artists", sub, "ico:1", 0x7B4FA3);
    FreeLocGroups(&g);
    BuildLocGroupsL(ls, 1, g);
    sub.Format(_L("%d albums"), g.Count());
    HUB("lx:albums", "Albums", sub, "ico:2", 0xC4572F);
    FreeLocGroups(&g);
    BuildLocGroupsL(ls, 2, g);
    sub.Format(_L("%d folders"), g.Count());
    HUB("lx:folders", "Folders", sub, "ico:3", 0x3A6EA5);
    HUB("lx:recent", "Recently added", _L("Newest files first"), "ico:6", 0x9C8A2E);
#undef HUB
    CleanupStack::PopAndDestroy();
    }

// the rows of a list of artists / albums / folders, or the songs of one of them
void CRealModel::LocalSelL(RPointerArray<CUiItem>& aItems, TDes& aTitle)
    {
    aTitle.Copy(_L("On this phone"));
    if (!iSvc->HasLocal() || !iLocalSel) return;
    CLocalScan& ls = iSvc->Local();
    TBuf8<8> p3;
    p3.Copy(iLocalSel->Left(5));
    if (*iLocalSel == _L8("lx:artists") || *iLocalSel == _L8("lx:albums") || *iLocalSel == _L8("lx:folders"))
        {
        TInt kind = *iLocalSel == _L8("lx:artists") ? 0 : (*iLocalSel == _L8("lx:albums") ? 1 : 2);
        aTitle.Copy(kind == 0 ? _L("Artists") : (kind == 1 ? _L("Albums") : _L("Folders")));
        RArray<TLocGroup> g;
        CleanupStack::PushL(TCleanupItem(FreeLocGroups, &g));
        BuildLocGroupsL(ls, kind, g);
        for (TInt i = 0; i < g.Count(); i++)
            {
            const TLocGroup& gr = g[i];
            yt::Str id("lx:");
            id += kind == 0 ? "a:" : (kind == 1 ? "b:" : "d:");
            id += tc::ToUtf8(*gr.iName);
            TBuf<100> sub;
            TPtrC nm(*gr.iName);
            if (kind == 2)
                {
                TPtrC full(*gr.iName);                       // show the last folder name, path in the sub line
                TPtrC trim = full.Left(full.Length() - 1);
                TInt sl = trim.LocateReverse('\\');
                nm.Set(sl >= 0 ? trim.Mid(sl + 1) : trim);
                sub.Format(_L("%d songs, %S"), gr.iCount, &full);
                }
            else if (kind == 1)
                {
                const CLocalSong& f = ls.At(gr.iFirst);
                sub.Format(_L("%d songs"), gr.iCount);
                if (f.iArtist && f.iArtist->Length()) { sub.Copy(f.iArtist->Left(50)); TBuf<24> c; c.Format(_L(", %d songs"), gr.iCount); sub.Append(c); }
                }
            else sub.Format(_L("%d songs"), gr.iCount);
            TBuf8<24> cov;
            if (kind != 2) cov.Copy(ls.At(gr.iFirst).iId);
            else cov.Copy(_L8("ico:3"));
            TUint32 col = KLocColors[(gr.iName->Length() + (*gr.iName)[0]) % 7];
            yt::Str cs = tc::Str8(cov);
            CUiItem* it = LocRowL(kind == 0 ? EKindArtist : (kind == 1 ? EKindAlbum : EKindPlaylist), id.c_str(), nm, sub, cs.c_str(), col);
            CleanupStack::PushL(it);
            aItems.AppendL(it);
            CleanupStack::Pop(it);
            }
        CleanupStack::PopAndDestroy();
        return;
        }
    // songs: a recent list, or one artist / album / folder
    TBool recent = *iLocalSel == _L8("lx:recent");
    TInt kind = -1;
    TFileName want;
    if (iLocalSel->Left(5) == _L8("lx:a:")) kind = 0;
    else if (iLocalSel->Left(5) == _L8("lx:b:")) kind = 1;
    else if (iLocalSel->Left(5) == _L8("lx:d:")) kind = 2;
    if (kind >= 0) tc::ToUtf16(iLocalSel->Mid(5), want);
    if (recent) aTitle.Copy(_L("Recently added"));
    else if (kind == 2)
        {
        TPtrC trim = want.Left(want.Length() - 1);
        TInt sl = trim.LocateReverse('\\');
        aTitle.Copy((sl >= 0 ? trim.Mid(sl + 1) : trim).Left(aTitle.MaxLength()));
        }
    else if (kind >= 0) aTitle.Copy(want.Left(aTitle.MaxLength()));
    if (recent)
        {
        TInt n = ls.Count();
        HBufC8* used = HBufC8::NewLC(Max(1, n));
        used->Des().SetLength(n);
        used->Des().Fill(0);
        for (TInt r = 0; r < 50 && r < n; r++)
            {
            TInt best = -1;
            for (TInt i = 0; i < n; i++)
                if ((*used)[i] == 0 && (best < 0 || ls.At(i).iMtime > ls.At(best).iMtime)) best = i;
            if (best < 0) break;
            used->Des()[best] = 1;
            TQItem q;
            ls.ToItem(best, q);
            CUiItem* it = ItemL(q); CleanupStack::PushL(it); aItems.AppendL(it); CleanupStack::Pop(it);
            }
        CleanupStack::PopAndDestroy(used);
        return;
        }
    TFileName key;
    for (TInt i = 0; i < ls.Count(); i++)
        {
        if (!LocKey(ls.At(i), kind, key) || key != want) continue;
        TQItem q;
        ls.ToItem(i, q);
        CUiItem* it = ItemL(q); CleanupStack::PushL(it); aItems.AppendL(it); CleanupStack::Pop(it);
        }
    }

void CRealModel::LocalOpenL(const CUiItem& aItem)
    {
    if (!iSvc->HasLocal()) return;
    if (*aItem.iId == _L8("lx:songs")) { OpenListL(EKeyLocal, EFalse); return; }
    if (*aItem.iId == _L8("lx:shuffle"))
        {
        CLocalScan& ls = iSvc->Local();
        RPointerArray<CUiItem> all;
        CleanupStack::PushL(TCleanupItem(ResetItems, &all));
        for (TInt i = 0; i < ls.Count(); i++)
            {
            TQItem q;
            ls.ToItem(i, q);
            CUiItem* it = ItemL(q); CleanupStack::PushL(it); all.AppendL(it); CleanupStack::Pop(it);
            }
        if (all.Count()) PlayItemsL(all, 0, ETrue);
        CleanupStack::PopAndDestroy();
        return;
        }
    HBufC8* sel = aItem.iId->AllocL();
    delete iLocalSel;
    iLocalSel = sel;
    OpenListL(EKeyLocalSel, EFalse);
    }

void CRealModel::OpenListL(TInt aKey, TBool aReplace)
    {
    if (!iHost) return;
    RPointerArray<CUiItem> items;
    CleanupStack::PushL(TCleanupItem(ResetItems, &items));
    TPtrC title, empty;
    TBuf<160> emptyBuf;
    switch (aKey)
        {
    case EKeyLiked:
        {
        const RQItemArray& l = iSvc->Library().Likes();
        for (TInt i = 0; i < l.Count(); i++) { CUiItem* it = ItemL(l[i]); CleanupStack::PushL(it); items.AppendL(it); CleanupStack::Pop(it); }
        title.Set(_L("Liked songs"));
        empty.Set(_L("Tap the thumb on the player to like a song."));
        break;
        }
    case EKeyHistory:
    case EKeyCached:
        {
        const RQItemArray& h = iPlayer->History();
        for (TInt i = 0; i < h.Count(); i++)
            {
            if (aKey == EKeyCached && !iPlayer->IsCached(h[i].iId)) continue;
            CUiItem* it = ItemL(h[i]); CleanupStack::PushL(it); items.AppendL(it); CleanupStack::Pop(it);
            }
        title.Set(aKey == EKeyHistory ? _L("History") : _L("Kept on the phone"));
        empty.Set(aKey == EKeyHistory ? _L("Songs you play show up here.") :
                  _L("Songs you play are kept here for offline listening."));
        break;
        }
    case EKeyLocal:
        {
        if (!iSvc->HasLocal())
            {
            title.Set(_L("On this phone"));
            empty.Set(_L("Local music is not available (see the log)."));
            break;
            }
        CLocalScan& ls = iSvc->Local();
        for (TInt i = 0; i < ls.Count(); i++)
            {
            TQItem q;
            ls.ToItem(i, q);
            CUiItem* it = ItemL(q); CleanupStack::PushL(it); items.AppendL(it); CleanupStack::Pop(it);
            }
        title.Set(_L("On this phone"));
        if (ls.Scanning()) emptyBuf.Copy(_L("Looking for music..."));
        else
            {
            TBuf<100> d;
            DirsSub(d);
            emptyBuf.Format(_L("No music found in %S. Change the folders in Settings."), &d);
            }
        empty.Set(emptyBuf);
        break;
        }
    case EKeyLocalHub:
        LocalHubL(items);
        title.Set(_L("On this phone"));
        empty.Set(_L("No music found. Change the folders in Settings."));
        break;
    case EKeyLocalSel:
        LocalSelL(items, emptyBuf);
        title.Set(emptyBuf);
        empty.Set(_L("Nothing here."));
        break;
    case EKeyDownloads:
        {
        const RQItemArray& d = iPlayer->Downloads();
        for (TInt i = 0; i < d.Count(); i++) { CUiItem* it = ItemL(d[i]); CleanupStack::PushL(it); items.AppendL(it); CleanupStack::Pop(it); }
        title.Set(_L("Downloads"));
        empty.Set(_L("Use Download in a song's ... menu to keep it for offline listening."));
        break;
        }
    default:
        break;
        }
    iHost->HostListL(title, empty, items, aKey, aReplace);
    CleanupStack::PopAndDestroy();
    }

void CRealModel::YtLibrary(TLibraryKind aKind)
    {
    if (!iSvc->SignedIn()) { Toast(_L("Sign in first (Settings)")); return; }
    Toast(_L("Loading..."));
    iLibChoose = EFalse;
    iLibReq = Max(0, iSvc->Library(aKind));
    }

void CRealModel::LibraryL(TInt aArg)
    {
    switch (aArg)
        {
    case ELibLiked: OpenListL(EKeyLiked, EFalse); break;
    case ELibHistory: OpenListL(EKeyHistory, EFalse); break;
    case ELibCached: OpenListL(EKeyCached, EFalse); break;
    case ELibDownloads: OpenListL(EKeyDownloads, EFalse); break;
    case ELibLocal:
        if (iSvc->HasLocal() && iSvc->Local().Count() == 0 && !iSvc->Local().Scanning()) { iScanLoud = EFalse; iSvc->RescanLocal(); }
        OpenListL(EKeyLocalHub, EFalse);
        break;
    case ELibMyPlaylists: YtLibrary(ELibPlaylists); break;
    case ELibYtAlbums: YtLibrary(ELibAlbums); break;
    case ELibYtArtists: YtLibrary(ELibArtists); break;
    case ELibYtSongs: YtLibrary(ELibSongs); break;
    case ELibYtHistory: YtLibrary(ELibHistoryYt); break;
    case ELibVideos: VideosListL(); break;
    case ELibYtLiked:
        {
        CUiItem* it = CUiItem::NewL(EKindPlaylist, "VLLL", "Liked videos", NULL, NULL, "Your likes on YouTube", NULL, 0);
        CleanupStack::PushL(it);
        if (iHost) iHost->HostOpenL(EPageDetail, it);
        CleanupStack::PopAndDestroy(it);
        break;
        }
    case ELibNewPlaylist:
        {
        if (!iSvc->SignedIn()) { Toast(_L("Sign in first (Settings)")); break; }
        TBuf<128> name;
        if (!QueryText(_L("Playlist name"), name)) break;
        name.Trim();
        if (name.Length()) iSvc->CreatePlaylist(name, KNullDesC8);
        break;
        }
    case ELibSignIn: SignIn(EFalse); break;
    case ELibSettings: if (iHost) iHost->HostOpenL(EPageSettings, NULL); break;
    default: break;
        }
    }

TBool CRealModel::RowsL(TInt aPage, RPointerArray<CUiRow>& aRows)
    {
    TBuf<160> sub;
#define TITLE(t) { CUiRow* r = CUiRow::NewLC(0, t, KNullDesC, -1); aRows.AppendL(r); CleanupStack::Pop(r); }
#define ROW(a, t, s, ic) { CUiRow* r = CUiRow::NewLC(a, t, s, ic); aRows.AppendL(r); CleanupStack::Pop(r); }
    CSettings& st = iSvc->Settings();
    if (aPage == EPageLibrary)
        {
        TITLE(_L("YouTube account"));
        if (iSvc->SignedIn())
            {
            ROW(ELibYtHistory, _L("History"), _L("What you watched"), EIcQueue);
            ROW(ELibYtAlbums, _L("Watch later"), KNullDesC, EIcLibrary);
            ROW(ELibYtSongs, _L("Liked videos"), _L("Your likes on YouTube"), EIcThumbUpOn);
            ROW(ELibMyPlaylists, _L("Your playlists"), KNullDesC, EIcQueue);
            ROW(ELibYtArtists, _L("Channels"), _L("Channels you subscribe to"), EIcPerson);
            ROW(ELibNewPlaylist, _L("New playlist"), KNullDesC, EIcPlus);
            }
        else
            ROW(ELibSignIn, _L("Sign in with a cookie"), KCookieHint, EIcPerson);
        TITLE(_L("On this phone"));
        {
        TFileName dir;
        CVideoFetch::YtDir(iFs, dir);
        sub.Copy(_L("Saved in "));
        sub.Append(dir);
        }
        ROW(ELibVideos, _L("Downloaded videos"), sub, EIcDl);
        TITLE(_L("App"));
        ROW(ELibSettings, _L("Settings"), _L("Quality, playback, account"), EIcGear);
        return ETrue;
        }
    if (aPage != EPageSettings) return EFalse;
    TITLE(_L("Account"));
    if (iSvc->SignedIn())
        {
        const yt::Account& a = iSvc->Account();
        HBufC* n = tc::ToUtf16L(a.name.empty() ? yt::Str("Signed in") : a.name);
        CleanupStack::PushL(n);
        sub.Copy(_L("Tap to sign out"));
        ROW(ESkSignOut, *n, sub, EIcPerson);
        CleanupStack::PopAndDestroy(n);
        }
    else ROW(ESkSignIn, _L("Sign in with a cookie"), KCookieHint, EIcPerson);
    TITLE(_L("Playback"));
    sub.Format(_L("%dp (tap to change)"), st.iVideoHeight);
    ROW(ESkQuality, _L("Video quality"), sub, EIcVideo);
    ROW(ESkAutoplay, _L("Autoplay"), st.iAutoplay ? _L("On: the next video plays at the end") : _L("Off"), EIcShuffle);
    SleepSub(sub);
    if (sub.Length() == 0) sub.Copy(_L("Off"));
    ROW(ESkSleep, _L("Sleep timer"), sub, EIcVideo);
    TITLE(_L("Text"));
    ROW(ESkRomanize, _L("Romanise titles"), st.iRomanize ? _L("On: Indic scripts in Latin letters") : _L("Off"), EIcVideo);
    TITLE(_L("Storage and network"));
    {
    TFileName dir;
    CVideoFetch::YtDir(iFs, dir);
    sub.Copy(_L("Videos are saved in "));
    sub.Append(dir);
    }
    ROW(ESkRetryDl, _L("Downloads"), sub, EIcDl);
    ROW(ESkClear, _L("Clear the cache"), _L("Downloaded videos are kept"), EIcMinus);
    ROW(ESkAp, _L("Access point"), st.iIap ? _L("Chosen") : _L("Phone default"), EIcExploreO);
    TITLE(_L("App"));
    ROW(ESkFake, _L("UI test mode"), _L("Made-up data + scroll test on the next start, once"), EIcGear);
    ROW(KSetBench, _L("Scroll test"), _L("60 rows, frame stats in the log"), EIcQueue);
    sub.Copy(_L8("RetroTube " RT_VERSION));
    ROW(ESkAbout, _L("About"), sub, EIcLogo);
    ROW(KSetExit, _L("Exit"), _L("Close RetroTube (stops playback)"), EIcClose);
#undef TITLE
#undef ROW
    return ETrue;
    }

// ------------------------------------------------------------------ settings
TBool CRealModel::PickFolderL(const TDesC& aTitle, const TDesC& aStart, TDes& aOut)
    {
    TFileName path(aStart);
    for (;;)
        {
        CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(16);
        CleanupStack::PushL(o);
        RPointerArray<HBufC> names;
        if (path.Length() == 0)
            {
            CLocalScan::ListDrives(iFs, names);
            for (TInt i = 0; i < names.Count(); i++) o->AppendL(*names[i]);
            TBuf<64> t(aTitle.Left(50));
            t.Append(_L(": drive"));
            TInt k = Choose(t, *o);
            if (k >= 0 && k < names.Count()) path.Copy(*names[k]);
            names.ResetAndDestroy();
            CleanupStack::PopAndDestroy(o);
            if (k < 0) return EFalse;
            continue;
            }
        CLocalScan::ListFolders(iFs, path, names);
        o->AppendL(_L("Use this folder"));
        o->AppendL(_L("New folder..."));
        o->AppendL(_L(".. (up)"));
        for (TInt i = 0; i < names.Count(); i++) o->AppendL(*names[i]);
        TInt k = Choose(path, *o);
        TFileName next(path);
        if (k >= 3 && k - 3 < names.Count())
            {
            if (next.Length() + names[k - 3]->Length() + 1 < next.MaxLength())
                { next.Append(*names[k - 3]); next.Append('\\'); }
            }
        names.ResetAndDestroy();
        CleanupStack::PopAndDestroy(o);
        if (k < 0) return EFalse;
        if (k == 0) { aOut.Copy(path); return ETrue; }
        if (k == 1)
            {
            TBuf<64> nm;
            if (QueryText(_L("New folder name"), nm))
                {
                nm.Trim();
                TFileName p2(path);
                if (p2.Length() + nm.Length() + 1 < p2.MaxLength()) { p2.Append(nm); p2.Append('\\'); }
                else nm.Zero();
                if (nm.Length() && iFs.MkDirAll(p2) == KErrNone) path.Copy(p2);
                else Toast(_L("Cannot create that folder"));
                }
            continue;
            }
        if (k == 2)
            {
            TFileName parent;
            if (CLocalScan::ParentOf(path, parent)) path.Copy(parent);
            else path.Zero();
            continue;
            }
        path.Copy(next);
        }
    }

void CRealModel::MusicDirsL()
    {
    CSettings& st = iSvc->Settings();
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(8);
    CleanupStack::PushL(o);
    o->AppendL(_L("Add a folder..."));
    for (TInt i = 0; i < st.iMusicDirs.Count(); i++)
        {
        TBuf<160> t(_L("Remove "));
        t.Append(st.iMusicDirs[i]->Left(150));
        o->AppendL(t);
        }
    o->AppendL(_L("Reset to default"));
    TInt k = Choose(_L("Music folders"), *o);
    CleanupStack::PopAndDestroy(o);
    if (k < 0) return;
    if (k == 0)
        {
        TFileName d;
        if (!PickFolderL(_L("Add music folder"), KNullDesC, d)) return;
        st.AddMusicDirL(d);
        Toast(_L("Added. Looking for music..."));
        }
    else if (k <= st.iMusicDirs.Count())
        {
        st.RemoveMusicDir(k - 1);
        Toast(_L("Removed"));
        }
    else
        {
        st.SetMusicDirsDefault();
        Toast(_L("Folders reset"));
        }
    st.Save();
    iScanLoud = ETrue;
    iSvc->RescanLocal();
    Notify(EChgLibrary);
    }

void CRealModel::DownloadDirL()
    {
    CSettings& st = iSvc->Settings();
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(2);
    CleanupStack::PushL(o);
    o->AppendL(_L("Choose a folder..."));
    o->AppendL(_L("Use app storage"));
    TInt k = Choose(_L("Download folder"), *o);
    CleanupStack::PopAndDestroy(o);
    if (k == 0)
        {
        TFileName d;
        if (!PickFolderL(_L("Download folder"), st.iDownloadDir, d)) return;
        st.iDownloadDir.Copy(d);
        st.Save();
        iPlayer->SetExportDir(d);
        TInt n = iPlayer->ExportSaved();
        LogF("moved %d saved songs", n);
        TBuf<200> t(_L("New downloads go to "));
        t.Append(d.Left(170));
        Toast(t);
        }
    else if (k == 1)
        {
        st.iDownloadDir.Zero();
        st.Save();
        iPlayer->SetExportDir(KNullDesC);
        Toast(_L("Downloads stay in app storage"));
        }
    Notify(EChgLibrary);
    }

void CRealModel::AccessPointL()
    {
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(8);
    CleanupStack::PushL(o);
    RArray<TUint32> ids;
    CleanupClosePushL(ids);
    o->AppendL(_L("Phone default"));
    ids.AppendL(0);
    CCommsDatabase* db = CCommsDatabase::NewL(EDatabaseTypeIAP);
    CleanupStack::PushL(db);
    CCommsDbTableView* v = db->OpenTableLC(TPtrC(IAP));
    TInt err = v->GotoFirstRecord();
    while (err == KErrNone)
        {
        TBuf<KCommsDbSvrMaxFieldLength> name;
        TUint32 id = 0;
        TRAPD(e, v->ReadTextL(TPtrC(COMMDB_NAME), name); v->ReadUintL(TPtrC(COMMDB_ID), id));
        if (e == KErrNone) { o->AppendL(name); ids.AppendL(id); }
        err = v->GotoNextRecord();
        }
    CleanupStack::PopAndDestroy(2);    // v, db
    TInt k = Choose(_L("Access point"), *o);
    if (k >= 0)
        {
        CSettings& st = iSvc->Settings();
        st.iIap = (TInt)ids[k];
        st.Save();
        iSvc->ApplySettings();
        TBuf<80> t(_L("Connects with "));
        t.Append((*o)[k].Left(60));
        Toast(t);
        for (TInt f = 0; f < EFeedCount; f++)       // reload what failed
            if (iState[f] == ELoadError)
                {
                if (f == EFeedHome) LoadHome();
                else if (f == EFeedExplore) Busy(f, iSvc->Explore());
                }
        Notify(EChgLibrary);
        }
    CleanupStack::PopAndDestroy(2);    // ids, o
    }

void CRealModel::SignIn(TBool aQuiet)
    {
    iAuthQuiet = aQuiet;
    iAccountReq = iSvc->SignIn();
    }

void CRealModel::SignOutL()
    {
    CDesCArrayFlat* o = new (ELeave) CDesCArrayFlat(2);
    CleanupStack::PushL(o);
    o->AppendL(_L("Sign out (deletes cookie.txt)"));
    o->AppendL(_L("Cancel"));
    TInt k = Choose(_L("Sign out?"), *o);
    CleanupStack::PopAndDestroy(o);
    if (k != 0) return;
    iSvc->SignOut();
    iHavePlaylists = EFalse;
    iYtPlaylists.clear();
    Toast(_L("Signed out"));
    ReloadRoots();
    Notify(EChgLibrary);
    }

void CRealModel::SettingL(TInt aArg)
    {
    CSettings& st = iSvc->Settings();
    switch (aArg)
        {
    case ESkSignIn: SignIn(EFalse); break;
    case ESkSignOut: SignOutL(); break;
    case ESkLb:
        {
        TBuf<128> t;
        tc::ToUtf16(st.iLbToken, t);
        if (!QueryText(_L("ListenBrainz user token (empty = off)"), t)) break;
        t.Trim();
        tc::ToUtf8(t, st.iLbToken);
        st.Save();
        if (iSvc->HasScrobbler()) iSvc->Scrobbler().TokenChanged();
        Toast(t.Length() ? _L("ListenBrainz on") : _L("ListenBrainz off"));
        break;
        }
    case ESkAutoplay: SetSetting(ESetAutoplay, !st.iAutoplay); break;
    case ESkQuality: QualityMenuL(); if (iHost) iHost->HostRefresh(); break;
    case ESkSleep: SleepMenuL(); break;
    case ESkRomanize:
        SetSetting(ESetRomanize, !st.iRomanize);
        Toast(st.iRomanize ? _L("Romanised titles on") : _L("Romanised titles off"));
        break;
    case ESkMusicDirs: MusicDirsL(); break;
    case ESkRescan:
        iScanLoud = ETrue;
        iSvc->RescanLocal();
        Toast(_L("Looking for music..."));
        break;
    case ESkDlDir: DownloadDirL(); break;
    case ESkRetryDl: VideosListL(); break;     // the Downloads row: the downloaded videos
    case ESkClear:
        {
        TInt n = iPlayer->ClearCache();
        TBuf<40> t;
        t.Format(_L("Removed %d files"), n);
        Toast(t);
        break;
        }
    case ESkAp: AccessPointL(); break;
    case ESkStartOn:
        st.iStartOn = st.iStartOn ? 0 : 1;
        st.Save();
        Toast(st.iStartOn ? _L("Starts on: On this phone") : _L("Starts on: Home"));
        break;
    case ESkFake:
        {
        TEntry e;
        if (iFs.Entry(KFakeUiFlag, e) == KErrNone)
            {
            iFs.Delete(KFakeUiFlag);
            Toast(_L("UI test mode cancelled"));
            }
        else
            {
            RFile f;
            if (f.Replace(iFs, KFakeUiFlag, EFileWrite) == KErrNone) f.Close();
            Toast(_L("UI test mode on the next start (once)"));
            }
        break;
        }
    case ESkAbout:
        {
        TBuf<80> t;
        t.Copy(_L8("RetroTube " RT_VERSION ": unofficial YouTube client"));
        Toast(t);
        break;
        }
    case KSetExit: if (iHost) iHost->HostExit(); return;
    default: break;
        }
    Notify(EChgLibrary);
    }

TBool CRealModel::UiAction(TInt aAct, TInt aArg, const CUiItem* aItem)
    {
    TInt err = KErrNone;
    switch (aAct)
        {
    case EActOpen:
        if (!aItem || aItem->iId->Left(3) != _L8("lx:")) return EFalse;
        TRAP(err, LocalOpenL(*aItem));
        break;
    case EActLib: TRAP(err, LibraryL(aArg)); break;
    case EActSetting:
        if (aArg == KSetBench) return EFalse;       // the view's scroll test
        TRAP(err, SettingL(aArg));
        break;
    case EActAppMenu: TRAP(err, AppMenuL()); break;
    case EActChip:
        iChip = iChip == aArg ? -1 : aArg;
        LoadHome();
        break;
    case EActWatchBtn: TRAP(err, WatchBtnL(aArg)); break;
    case EActWatchOpen: TRAP(err, WatchOpenL(aArg)); break;
    default:
        return EFalse;
        }
    (void)aItem;
    if (err != KErrNone) { LogF("ui action %d: %d", aAct, err); Toast(_L("Something went wrong")); }
    return ETrue;
    }

// ------------------------------------------------------------------ local music
void CRealModel::LocalScanDone(TInt aErr)
    {
    LogF("local scan done %d: %d songs", aErr, iSvc->HasLocal() ? iSvc->Local().Count() : 0);
    if (iScanLoud)
        {
        TBuf<40> t;
        LocalSub(t);
        Toast(t);
        iScanLoud = EFalse;
        }
    if (iHost && iHost->HostPageKey() == EKeyLocal) TRAP_IGNORE(OpenListL(EKeyLocal, ETrue));
    if (iHost && iHost->HostPageKey() == EKeyLocalHub) TRAP_IGNORE(OpenListL(EKeyLocalHub, ETrue));
    Notify(EChgLibrary);
    }

// ------------------------------------------------------------------ thumbnails
void CRealModel::FetchThumb(const TDesC8& aUrl)
    {
    HBufC8* u = aUrl.Alloc();
    if (!u) return;
    if (iThumbQ.Append(u) != KErrNone) { delete u; return; }
    if (!iThumbCb->IsActive()) iThumbCb->CallBack();
    }

TInt CRealModel::ThumbCb(TAny* aSelf)
    {
    static_cast<CRealModel*>(aSelf)->ThumbPump();
    return 0;
    }

void CRealModel::ThumbPump()
    {
    // CUiThumbs asks from inside its Get(): answer later, from here
    HB_STAGE("thumb pump");
    while (iThumbQ.Count())
        {
        HBufC8* u = iThumbQ[0];
        iThumbQ.Remove(0);
        TFileName path;
        if (!iSvc->HasThumbs()) { if (iUiThumbs) iUiThumbs->FileFailed(*u); }
        else if (iSvc->Thumbs().FilePath(*u, path)) { if (iUiThumbs) iUiThumbs->FileReady(*u, path); }
        else if (u->Left(4) == _L8("loc:"))
            {
            // a song on the phone: cut its embedded cover out of the file into the thumbnail cache
            TBuf<24> id;
            id.Copy(*u);
            const CLocalSong* s = iSvc->HasLocal() ? iSvc->Local().FindId(id) : NULL;
            if (s && s->iPath && CLocalScan::ExtractCover(iFs, *s->iPath, path) && iUiThumbs) iUiThumbs->FileReady(*u, path);
            else if (iUiThumbs) iUiThumbs->FileFailed(*u);
            }
        else iSvc->Thumbs().Fetch(*u);
        delete u;
        }
    }

void CRealModel::ThumbReady(const TDesC8& aUrl)
    {
    TFileName path;
    if (!iUiThumbs) return;
    if (iSvc->HasThumbs() && iSvc->Thumbs().FilePath(aUrl, path)) iUiThumbs->FileReady(aUrl, path);
    else iUiThumbs->FileFailed(aUrl);
    }

void CRealModel::ThumbFailed(const TDesC8& aUrl)
    {
    if (iUiThumbs) iUiThumbs->FileFailed(aUrl);
    }

void CRealModel::ThumbDropped(const TDesC8& aUrl)
    {
    if (iUiThumbs) iUiThumbs->FileDropped(aUrl);
    }

TInt CRealModel::NetPending()
    {
    return iSvc->Hub().Net().Pending();
    }

// While a song plays and nothing needs the network, close the Wi-Fi connection after 20 s: an idle
// but open connection keeps the Wi-Fi radio busy, and that makes Bluetooth music (earbuds) stutter.
void CRealModel::NetIdleTick()
    {
    VideoSleepTick();
    if (iHomeRetryIn > 0 && --iHomeRetryIn == 0 && iState[EFeedHome] == ELoadError)
        {
        iHomeRetries++;
        LogF("home: trying again by itself (%d)", iHomeRetries);
        if (iSvc->Hub().Net().Offline()) iSvc->Hub().Net().RetryNow();
        LoadHome();
        }
    static TInt idle = 0;
    TBool playing = iPlayer && iPlayer->State() == EPlayPlaying;
    if (!playing || NetPending() > 0)
        {
        idle = 0;
        return;
        }
    if (++idle == 20)
        iSvc->Hub().Net().DropIdleConn();
    }

// ------------------------------------------------------------------ export naming / tags
void CRealModel::FileName(const TDesC& aTitle, const TDesC& aArtist, const TDesC& /*aAlbum*/, TDes& aOut)
    {
    yt::Str n = yt::SongFilename(tc::ToUtf8(aTitle), tc::ToUtf8(aArtist), yt::Str());
    tc::ToUtf16(n, aOut);
    }

HBufC8* CRealModel::Id3HeaderL(const TDesC& aTitle, const TDesC& aArtist, const TDesC& aAlbum)
    {
    yt::Str h = yt::Id3v23Header(tc::ToUtf8(aTitle), tc::ToUtf8(aArtist), tc::ToUtf8(aAlbum));
    return tc::Ptr8(h).AllocL();
    }
