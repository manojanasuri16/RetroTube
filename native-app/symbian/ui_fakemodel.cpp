// ui_fakemodel: see ui_fakemodel.h
#include <e32math.h>
#include "ui_fakemodel.h"
#include "ui_log.h"

static const char* const KFakeArtists[] =
    { "Arijit Singh", "A. R. Rahman", "Shreya Ghoshal", "Anirudh Ravichander", "Sid Sriram",
      "Daft Punk", "Nils Frahm", "Radiohead", "Ilaiyaraaja", "Bombay Jayashri", "Burial", "Bonobo" };
static const char* const KFakeWords[] =
    { "Midnight", "Rain", "Neon", "Monsoon", "Echoes", "Gold", "River", "Paper", "Static", "Ember",
      "Velvet", "Orbit", "Tides", "Lanterns", "Glass", "Northern" };
static const TUint32 KFakeCols[] =
    { 0xE0574A, 0xF0A030, 0xE8D04A, 0x6CC04A, 0x3FB8A8, 0x4A90E0, 0x7A5CE0, 0xC050C0, 0xE05A8A, 0x8A8A8A,
      0x5A7A3A, 0x3A5A8A };
static const char* const KFakeLyrics[] =
    { "", "Lights on the water, slow and low", "Every street remembers where we go",
      "Hold the line until the morning comes", "Count the echoes, count the drums", "",
      "Paper boats along the monsoon road", "Carry every word we never told",
      "Turn it up and let the city sing", "We were young and we were everything", "",
      "Lights on the water, slow and low", "Every street remembers where we go",
      "Hold the line until the morning comes", "(instrumental)" };

CUiFakeModel* CUiFakeModel::NewL()
    {
    CUiFakeModel* self = new (ELeave) CUiFakeModel;
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
    }

void CUiFakeModel::ConstructL()
    {
    iLoadTimer = CPeriodic::NewL(CActive::EPriorityStandard);
    iTick = CPeriodic::NewL(CActive::EPriorityStandard);
    iVolume = 600;
    iSettings[ESetAutoplay] = 1;
    iIndex = -1;
    iQuery = HBufC8::NewL(0);
    iSubject = HBufC8::NewL(0);
    }

CUiFakeModel::~CUiFakeModel()
    {
    delete iLoadTimer;
    delete iTick;
    for (TInt i = 0; i < EFeedCount; i++) iShelves[i].ResetAndDestroy();
    iQueue.ResetAndDestroy();
    iLiked.ResetAndDestroy();
    delete iLyrics;
    delete iQuery;
    delete iSubject;
    }

void CUiFakeModel::Notify(TInt aWhat, TInt aFeed)
    {
    if (iObs) iObs->ModelChanged(aWhat, aFeed);
    }

// ------------------------------------------------------------------ fake data
CUiItem* CUiFakeModel::ItemL(TInt aKind, TInt aN, const char* aWhat)
    {
    TBuf8<120> title;
    TBuf8<40> id;
    TBuf8<16> thumb;
    const char* w1 = KFakeWords[aN % 16];
    const char* w2 = KFakeWords[(aN * 7 + 3) % 16];
    if (aWhat && *aWhat)
        title.Format(_L8("%s %s (%s)"), w1, w2, aWhat);
    else if (aKind == EKindArtist)
        title.Format(_L8("%s"), KFakeArtists[aN % 12]);
    else if (aKind == EKindMood)
        title.Format(_L8("%s"), w1);
    else
        title.Format(_L8("%s %s"), w1, w2);
    title.Append('\0');
    id.Format(_L8("fake%d_%d"), aKind, aN);
    id.Append('\0');
    thumb.Format(_L8("stub:%d"), aN % 12 + 1);
    thumb.Append('\0');
    const char* artist = KFakeArtists[(aN * 5) % 12];
    const char* sub = NULL;
    if (aKind == EKindAlbum) sub = "Album";
    else if (aKind == EKindPlaylist) sub = "Playlist";
    else if (aKind == EKindArtist) sub = "Artist";
    CUiItem* it = CUiItem::NewL(aKind, (const char*)id.Ptr(), (const char*)title.Ptr(),
                                aKind == EKindArtist ? NULL : artist, "Fake album", sub,
                                aKind == EKindMood ? NULL : (const char*)thumb.Ptr(),
                                aKind == EKindSong || aKind == EKindVideo ? 140 + (aN * 53) % 180 : 0);
    it->iColor = KFakeCols[(aN * 5 + aKind) % 12];
    return it;
    }

CUiShelf* CUiFakeModel::ShelfL(const char* aTitle, TInt aStyle, TInt aKind, TInt aCount, TInt aSeed, const char* aWhat)
    {
    CUiShelf* s = CUiShelf::NewL(aTitle, aStyle);
    CleanupStack::PushL(s);
    for (TInt i = 0; i < aCount; i++)
        {
        CUiItem* it = ItemL(aKind, aSeed + i, aWhat);
        CleanupStack::PushL(it);
        s->AppendL(it);
        CleanupStack::Pop(it);
        }
    CleanupStack::Pop(s);
    return s;
    }

void CUiFakeModel::BuildFeedL(TInt aFeed)
    {
    RPointerArray<CUiShelf>& out = iShelves[aFeed];
    out.ResetAndDestroy();
#define ADD(x) { CUiShelf* sh_ = (x); CleanupStack::PushL(sh_); out.AppendL(sh_); CleanupStack::Pop(sh_); }
    switch (aFeed)
        {
    case EFeedHome:
        ADD(ShelfL("Listen again", EShelfRow, EKindSong, 12, 0, NULL));
        ADD(ShelfL("Quick picks", EShelfAuto, EKindSong, 8, 20, NULL));
        ADD(ShelfL("Mixed for you", EShelfRow, EKindPlaylist, 8, 40, NULL));
        ADD(ShelfL("New releases", EShelfRow, EKindAlbum, 10, 60, NULL));
        ADD(ShelfL("Trending now", EShelfAuto, EKindSong, 6, 80, NULL));
        ADD(ShelfL("Your favourite artists", EShelfRow, EKindArtist, 10, 3, NULL));
        ADD(ShelfL("Forgotten favourites", EShelfAuto, EKindSong, 10, 100, NULL));
        break;
    case EFeedExplore:
        ADD(ShelfL("New albums & singles", EShelfRow, EKindAlbum, 12, 120, NULL));
        ADD(ShelfL("Moods & genres", EShelfAuto, EKindMood, 10, 140, NULL));
        ADD(ShelfL("Top songs", EShelfAuto, EKindSong, 10, 160, NULL));
        ADD(ShelfL("Trending playlists", EShelfRow, EKindPlaylist, 10, 180, NULL));
        break;
    case EFeedSearch:
        {
        static const TInt KKinds[] = { EKindSong, EKindVideo, EKindAlbum, EKindArtist, EKindPlaylist };
        iQuery->Des().SetLength(Min(iQuery->Length(), 40));
        TBuf8<48> q(*iQuery);
        q.Append('\0');
        ADD(ShelfL("", EShelfList, KKinds[iFilter % 5], 20, 200, (const char*)q.Ptr()));
        break;
        }
    case EFeedDetail:
        if (iSubjectKind == EKindArtist)
            {
            ADD(ShelfL("Top songs", EShelfList, EKindSong, 5, 220, NULL));
            ADD(ShelfL("Albums", EShelfRow, EKindAlbum, 8, 230, NULL));
            ADD(ShelfL("Fans might also like", EShelfRow, EKindArtist, 8, 5, NULL));
            }
        else
            {
            ADD(ShelfL("", EShelfList, EKindSong, 12, 240, NULL));
            ADD(ShelfL("More like this", EShelfRow, EKindAlbum, 8, 260, NULL));
            }
        break;
    case EFeedRelated:
        ADD(ShelfL("You might also like", EShelfList, EKindSong, 8, 280, NULL));
        ADD(ShelfL("Similar artists", EShelfList, EKindArtist, 4, 7, NULL));
        break;
    default:
        break;
        }
#undef ADD
    }

// ------------------------------------------------------------------ feeds
TInt CUiFakeModel::Feed(TInt aFeed, const RPointerArray<CUiShelf>*& aShelves)
    {
    if (aFeed < 0 || aFeed >= EFeedCount) { aShelves = NULL; return ELoadNone; }
    aShelves = &iShelves[aFeed];
    return iFeedState[aFeed];
    }

const TDesC& CUiFakeModel::FeedError(TInt /*aFeed*/)
    {
    _LIT(KErr, "Could not load (fake)");
    return KErr;
    }

void CUiFakeModel::Request(TInt aFeed, const CUiItem* aItem, const TDesC& aQuery, TInt aFilter)
    {
    if (aFeed < 0 || aFeed >= EFeedCount) return;
    if (aFeed == EFeedSearch)
        {
        HBufC8* q = HBufC8::New(aQuery.Length());
        if (q) { q->Des().Copy(aQuery); delete iQuery; iQuery = q; }
        iFilter = aFilter;
        }
    if (aFeed == EFeedDetail && aItem)
        iSubjectKind = aItem->iKind;
    // the old shelves stay valid until the load completes (then EChgFeed)
    iShelves[aFeed].ResetAndDestroy();
    iFeedState[aFeed] = ELoadBusy;
    iPending |= 1 << aFeed;
    if (!iLoadTimer->IsActive())
        iLoadTimer->Start(350000, 350000, TCallBack(LoadCb, this));
    // tell the pages now (they show the skeleton rows); asynchronous to the
    // caller would be nicer, but pages guard against a rebuild inside a build
    Notify(EChgFeed, aFeed);
    }

TInt CUiFakeModel::LoadCb(TAny* aSelf)
    {
    static_cast<CUiFakeModel*>(aSelf)->Loaded();
    return 0;
    }

void CUiFakeModel::Loaded()
    {
    iLoadTimer->Cancel();
    TInt pending = iPending;
    iPending = 0;
    for (TInt f = 0; f < EFeedCount; f++)
        if (pending & (1 << f))
            {
            TRAPD(err, BuildFeedL(f));
            iFeedState[f] = err == KErrNone ? ELoadOk : ELoadError;
            Notify(EChgFeed, f);
            }
    if (iLyricsPending)
        {
        iLyricsPending = EFalse;
        TRAPD(err, MakeLyricsL());
        iLyricsState = err == KErrNone ? ELoadOk : ELoadError;
        Notify(EChgLyrics, -1);
        }
    if (iStartPending)
        {
        iStartPending = EFalse;
        if (iState == EUiLoading)
            {
            iState = EUiPlaying;
            if (!iTick->IsActive()) iTick->Start(1000000, 1000000, TCallBack(TickCb, this));
            Notify(EChgPlayer, -1);
            }
        }
    }

// ------------------------------------------------------------------ player
const CUiItem* CUiFakeModel::Current()
    {
    if (iIndex < 0 || iIndex >= iQueue.Count()) return NULL;
    return iQueue[iIndex];
    }

void CUiFakeModel::MakeLyricsL()
    {
    delete iLyrics;
    iLyrics = NULL;
    CUiLyrics* l = new (ELeave) CUiLyrics;
    CleanupStack::PushL(l);
    l->iSynced = ETrue;
    TInt n = sizeof(KFakeLyrics) / sizeof(KFakeLyrics[0]);
    TInt step = iDurMs > 0 ? iDurMs / (n + 1) : 8000;
    for (TInt i = 0; i < n; i++)
        l->AppendL(step / 2 + i * step, KFakeLyrics[i]);
    CleanupStack::Pop(l);
    iLyrics = l;
    }

void CUiFakeModel::StartTrack(TInt aIndex)
    {
    if (aIndex < 0 || aIndex >= iQueue.Count()) return;
    iIndex = aIndex;
    iPosMs = 0;
    iDurMs = iQueue[iIndex]->iDurSecs > 0 ? iQueue[iIndex]->iDurSecs * 1000 : 200000;
    iState = EUiLoading;
    iTick->Cancel();
    delete iLyrics;
    iLyrics = NULL;
    iLyricsState = ELoadBusy;
    iLyricsPending = ETrue;
    iStartPending = ETrue;
    if (!iLoadTimer->IsActive())
        iLoadTimer->Start(350000, 350000, TCallBack(LoadCb, this));
    Notify(EChgPlayer | EChgQueue | EChgLyrics, -1);
    }

void CUiFakeModel::PlayItemsL(const RPointerArray<CUiItem>& aItems, TInt aIndex, TBool aShuffle)
    {
    RPointerArray<CUiItem> q;
    CleanupClosePushL(q);
    for (TInt i = 0; i < aItems.Count(); i++)
        {
        if (!aItems[i]->IsTrack()) continue;
        if (i == aIndex) aIndex = q.Count();
        CUiItem* c = aItems[i]->CloneL();
        CleanupStack::PushL(c);
        q.AppendL(c);
        CleanupStack::Pop(c);
        }
    if (q.Count() == 0) { q.ResetAndDestroy(); CleanupStack::PopAndDestroy(&q); return; }
    if (aShuffle)
        {
        TInt64 seed = User::TickCount();
        for (TInt i = q.Count() - 1; i > 0; i--)
            {
            TInt j = Math::Rand(seed) % (i + 1);
            CUiItem* t = q[i]; q[i] = q[j]; q[j] = t;
            }
        aIndex = 0;
        }
    iQueue.ResetAndDestroy();
    for (TInt i = 0; i < q.Count(); i++) iQueue.AppendL(q[i]);   // reserved by q: cannot fail badly
    CleanupStack::PopAndDestroy(&q);   // Close only (items now in iQueue)
    iShuffle = aShuffle;
    StartTrack(Max(0, Min(aIndex, iQueue.Count() - 1)));
    }

TInt CUiFakeModel::TickCb(TAny* aSelf)
    {
    static_cast<CUiFakeModel*>(aSelf)->Tick();
    return 0;
    }

void CUiFakeModel::Tick()
    {
    if (iState != EUiPlaying) return;
    iPosMs += 1000;
    if (iPosMs >= iDurMs)
        {
        if (iRepeat == EUiRepeatOne) { StartTrack(iIndex); return; }
        if (iIndex + 1 < iQueue.Count()) { StartTrack(iIndex + 1); return; }
        if (iRepeat == EUiRepeatAll && iQueue.Count()) { StartTrack(0); return; }
        iPosMs = iDurMs;
        iState = EUiPaused;
        iTick->Cancel();
        Notify(EChgPlayer, -1);
        return;
        }
    Notify(EChgPosition, -1);
    }

TBool CUiFakeModel::Liked(const CUiItem& aItem)
    {
    for (TInt i = 0; i < iLiked.Count(); i++)
        if (*iLiked[i] == *aItem.iId) return ETrue;
    return EFalse;
    }

void CUiFakeModel::Command(TInt aCmd, const CUiItem* aItem, TInt aArg)
    {
    switch (aCmd)
        {
    case ECmdToggle:
        if (iState == EUiPlaying) { iState = EUiPaused; iTick->Cancel(); }
        else if (iState == EUiPaused && Current())
            {
            iState = EUiPlaying;
            if (!iTick->IsActive()) iTick->Start(1000000, 1000000, TCallBack(TickCb, this));
            }
        Notify(EChgPlayer, -1);
        break;
    case ECmdNext:
        if (iIndex + 1 < iQueue.Count()) StartTrack(iIndex + 1);
        break;
    case ECmdPrev:
        if (iPosMs > 3000 || iIndex == 0) { iPosMs = 0; Notify(EChgPosition, -1); }
        else StartTrack(iIndex - 1);
        break;
    case ECmdSeekMs:
        iPosMs = Max(0, Min(aArg, iDurMs));
        Notify(EChgPosition, -1);
        break;
    case ECmdJump:
        StartTrack(aArg);
        break;
    case ECmdLike:
        if (aItem)
            {
            TBool found = EFalse;
            for (TInt i = 0; i < iLiked.Count(); i++)
                if (*iLiked[i] == *aItem->iId) { delete iLiked[i]; iLiked.Remove(i); found = ETrue; break; }
            if (!found)
                {
                HBufC8* id = aItem->iId->Alloc();
                if (id && iLiked.Append(id) != KErrNone) delete id;
                }
            Notify(EChgPlayer | EChgLibrary, -1);
            }
        break;
    case ECmdShuffle:
        iShuffle = !iShuffle;
        Notify(EChgPlayer | EChgQueue, -1);
        break;
    case ECmdRepeat:
        iRepeat = (iRepeat + 1) % 3;
        Notify(EChgPlayer | EChgQueue, -1);
        break;
    case ECmdVolume:
        iVolume = Max(0, Min(1000, iVolume + aArg * 100));
        Notify(EChgPlayer, -1);
        break;
    default:
        UiLog(_L("fake model: command %d not handled"), aCmd);
        break;
        }
    }

void CUiFakeModel::SetSetting(TInt aKey, TInt aValue)
    {
    if (aKey >= 0 && aKey < ESetCount) iSettings[aKey] = aValue;
    Notify(EChgLibrary, -1);
    }
