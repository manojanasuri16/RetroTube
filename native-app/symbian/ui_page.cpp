// ui_page: see ui_page.h. Geometry follows pys60/ui.py (360 px wide units).
#include <e32keys.h>
#include "ui_page.h"
#include "ui_view.h"
#include "ui_log.h"

const TInt KTileH = 256;
const TInt KTileSlots = 18;       // 18 x 256 px = 4608 px of content kept painted
const TInt KMaxRowItems = 12;     // a row's bitmap is as wide as all its cards
const TInt KRowCard = 176;        // row card width (16:9 picture), U() units
const TInt KMaxLikes = 2000;      // Liked music: load at most this many before a time sort
const TUint32 KUiGreen = 0xF1F1F1;     // the "on" look (Android: white with dark text)
const TUint32 KUiCardTint = 0x272727;
const TUint32 KUiSelTint = 0x2A2A2A;

_LIT(KSep, " \x2022 ");

static const TDesC& FilterName(TInt i)
    {
    _LIT(K0, "All"); _LIT(K1, "Videos"); _LIT(K2, "Channels"); _LIT(K3, "Playlists"); _LIT(K4, "Latest");
    switch (i) { case 0: return K0; case 1: return K1; case 2: return K2; case 3: return K3; default: return K4; }
    }
const TInt KFilters = 5;

static const TDesC& KindName(TInt aKind)
    {
    _LIT(KSong, "Video"); _LIT(KVideo, "Video"); _LIT(KAlbum, "Playlist"); _LIT(KPl, "Playlist");
    _LIT(KArtist, "Channel"); _LIT(KMood, "");
    switch (aKind)
        {
        case EKindSong: return KSong;
        case EKindVideo: return KVideo;
        case EKindAlbum: return KAlbum;
        case EKindPlaylist: return KPl;
        case EKindArtist: return KArtist;
        default: return KMood;
        }
    }

static void Songs(TInt n, TDes& aOut)
    {
    if (n == 1) aOut.Copy(_L("1 video"));
    else aOut.Format(_L("%d videos"), n);
    }

static void CleanupRows(TAny* aRows)
    {
    static_cast<RPointerArray<CUiRow>*>(aRows)->ResetAndDestroy();
    }

// ------------------------------------------------------------------ life
CUiPage* CUiPage::NewL(CUiView& aView, TInt aType, const CUiItem* aItem, const TDesC* aTitle)
    {
    CUiPage* self = new (ELeave) CUiPage(aView, aType);
    CleanupStack::PushL(self);
    self->ConstructL(aItem, aTitle);
    CleanupStack::Pop(self);
    return self;
    }

CUiPage::CUiPage(CUiView& aView, TInt aType)
    : CUiScreen(aView), iType(aType), iFeed(-1), iSortDone(-1), iLoggedN(-1)
    {
    }

void CUiPage::ConstructL(const CUiItem* aItem, const TDesC* aTitle)
    {
    if (aItem) iItem = aItem->CloneL();
    iYtLiked = iItem && *iItem->iId == _L8("VLLM");
    if (aTitle) iTitle = aTitle->AllocL();
    else if (iItem) iTitle = iItem->iTitle->AllocL();
    iTiles = CUiTiles::NewL(iView.W(), KTileH, KTileSlots, iView.Mode(), iView.Fonts(), *this);
    switch (iType)
        {
        case EPageHome: iFeed = EFeedHome; break;
        case EPageExplore: iFeed = EFeedExplore; break;
        case EPageSearch: iFeed = EFeedSearch; break;
        case EPageDetail: iFeed = EFeedDetail; break;
        default: iFeed = -1; break;
        }
    }

CUiPage::~CUiPage()
    {
    ClearBlocks();
    iBlocks.Close();
    iStrips.Close();
    iTexts.Close();
    iChipX.Close();
    iSorted.Close();                 // pointers only: the items belong to iOwn / the model
    iOrder.Close();
    iSel.Close();
    iOwn.ResetAndDestroy();
    delete iTiles;
    delete iItem;
    delete iTitle;
    delete iSub;
    delete iQuery;
    delete iEmpty;
    }

void CUiPage::ResetItems()
    {
    ClearBlocks();
    iSortSrc = NULL;                 // new items: order and selection are made again
    iOwn.ResetAndDestroy();
    }

void CUiPage::SetEmptyL(const TDesC& aText)
    {
    HBufC* t = aText.AllocL();
    delete iEmpty;
    iEmpty = t;
    }

void CUiPage::AdoptItemL(CUiItem* aItem)
    {
    iOwn.AppendL(aItem);
    iBuilt = EFalse;
    }

void CUiPage::SetSubL(const TDesC& aSub)
    {
    delete iSub;
    iSub = NULL;
    iSub = aSub.AllocL();
    }

void CUiPage::SetQueryL(const TDesC& aQuery)
    {
    HBufC* q = aQuery.AllocL();
    delete iQuery;
    iQuery = q;
    iScroll.SetPos(0);
    if (iQuery->Length() > 0)
        {
        iView.Model().Request(EFeedSearch, NULL, *iQuery, iFilter);
        iRequested = ETrue;
        }
    Rebuild();
    }

const TDesC& CUiPage::Title() const
    {
    _LIT(KHome, "Home"); _LIT(KExplore, "Subscriptions"); _LIT(KLibrary, "You"); _LIT(KSearch, "Search");
    _LIT(KSettings, "Settings");
    switch (iType)
        {
        case EPageHome: return KHome;
        case EPageExplore: return KExplore;
        case EPageLibrary: return KLibrary;
        case EPageSearch: return KSearch;
        case EPageSettings: return KSettings;
        default: return iTitle ? *iTitle : KNullDesC();
        }
    }

// ------------------------------------------------------------------ blocks
void CUiPage::ClearBlocks()
    {
    iBlocks.Reset();
    iStrips.ResetAndDestroy();
    iTexts.ResetAndDestroy();
    iChipX.Reset();
    iSorted.Reset();                 // may point into shelves the model is replacing
    iSortable = EFalse;
    iSortChips = EFalse;
    iDragStrip = NULL;
    iFlingStrip = NULL;
    iPress.iType = EActNone;
    iTotal = 0;
    iBuilt = EFalse;
    }

void CUiPage::Rebuild()
    {
    HB_STAGE("page rebuild");
    if (iBuilding) { iPending = ETrue; return; }   // a model callback inside BuildL
    iBuilding = ETrue;
    do
        {
        iPending = EFalse;
        DoRebuild();
        }
    while (iPending);
    iBuilding = EFalse;
    }

void CUiPage::DoRebuild()
    {
    // keep the sideways scroll of rows across a rebuild (same order of strips)
    RArray<TInt> keep;
    for (TInt i = 0; i < iStrips.Count(); i++)
        keep.Append(iStrips[i]->iScroll.Pos());
    TInt pos = iScroll.Pos();
    ClearBlocks();
    TRAPD(err, BuildL());
    if (err != KErrNone) UiLog(_L("page %d: build failed %d"), iType, err);
    for (TInt i = 0; i < iStrips.Count() && i < keep.Count(); i++)
        iStrips[i]->iScroll.SetPos(keep[i]);
    keep.Close();
    iBuilt = ETrue;
    iTiles->InvalidateAll();
    UpdateMax();
    iScroll.SetPos(pos);
    iView.Redraw();
    }

TUiBlock& CUiPage::AddL(TInt aKind, TInt aH)
    {
    TUiBlock b;
    Mem::FillZ(&b, sizeof(b));
    b.iKind = aKind;
    b.iY = iTotal;
    b.iH = aH;
    iBlocks.AppendL(b);
    iTotal += aH;
    return iBlocks[iBlocks.Count() - 1];
    }

const TDesC* CUiPage::TextL(const TDesC& aText)
    {
    HBufC* t = aText.AllocLC();
    iTexts.AppendL(t);
    CleanupStack::Pop(t);
    return t;
    }

void CUiPage::LibRowL(TInt aAct, TInt aArg, const TDesC& aTitle, const TDesC& aSub, TInt aIcon)
    {
    TUiBlock& b = AddL(EBLib, iView.U(64));
    b.iAct = aAct;
    b.iArg = aArg;
    b.iIcon = aIcon;
    b.iText = TextL(aTitle);
    b.iText2 = TextL(aSub);
    }

void CUiPage::RowL(const CUiShelf* aShelf)
    {
    TInt n = Min(aShelf->iItems.Count(), KMaxRowItems);
    TInt card = iView.U(KRowCard), gap = iView.U(12), x0 = iView.U(12);
    TInt w = x0 * 2 + n * (card + gap) - gap;
    TInt h = iView.U(4) + card * 9 / 16 + iView.U(80);
    CUiStrip* s = new (ELeave) CUiStrip(iBlocks.Count(), w, h);
    CleanupStack::PushL(s);
    iStrips.AppendL(s);
    CleanupStack::Pop(s);
    s->iScroll.SetMax(w - iView.W());
    TUiBlock& b = AddL(EBRow, h);
    b.iShelf = aShelf;
    b.iList = &aShelf->iItems;
    b.iStrip = s;
    }

TInt CUiPage::ChipCount() const
    {
    if (iSortChips) return ESortCount;
    if (!iHomeChips) return KFilters;
    const RPointerArray<HBufC>* s = NULL;
    iView.Model().Strings(EStrChips, s);
    return s ? s->Count() : 0;
    }

const TDesC& CUiPage::ChipName(TInt i) const
    {
    if (iSortChips) return SortName(i);
    if (!iHomeChips) return FilterName(i);
    const RPointerArray<HBufC>* s = NULL;
    iView.Model().Strings(EStrChips, s);
    if (!s || i < 0 || i >= s->Count()) return KNullDesC;
    return *(*s)[i];
    }

TInt CUiPage::ChipOn() const
    {
    if (iSortChips) return iSort;
    if (!iHomeChips) return iFilter;
    const RPointerArray<HBufC>* s = NULL;
    return iView.Model().Strings(EStrChips, s);
    }

void CUiPage::StringRowsL(TInt aWhich, TInt aMax)
    {
    const RPointerArray<HBufC>* s = NULL;
    iView.Model().Strings(aWhich, s);
    if (!s) return;
    for (TInt i = 0; i < s->Count() && i < aMax; i++)
        {
        TUiBlock& b = AddL(EBRecent, iView.U(48));
        b.iText = TextL(*(*s)[i]);
        b.iArg = aWhich * 1000 + i;
        b.iIcon = aWhich == EStrRecent ? EIcQueue : EIcSearch;
        }
    }

// rows from the model (real library / settings); EFalse: none
void CUiPage::ModelRowsL()
    {
    RPointerArray<CUiRow> rows;
    CleanupStack::PushL(TCleanupItem(CleanupRows, &rows));
    if (iView.Model().RowsL(iType, rows))
        {
        if (iType == EPageSettings)
            {
            TUiBlock& h = AddL(EBListHead, iView.U(72));
            h.iText = TextL(Title());
            if (iSub) h.iText2 = iSub;
            }
        for (TInt i = 0; i < rows.Count(); i++)
            {
            const CUiRow& r = *rows[i];
            if (r.iIcon < 0) AddL(EBTitle, iView.U(46)).iText = TextL(*r.iTitle);
            else LibRowL(iType == EPageSettings ? EActSetting : EActLib, r.iArg, *r.iTitle, *r.iSub, r.iIcon);
            }
        }
    CleanupStack::PopAndDestroy();     // rows
    }

void CUiPage::ChipsL()
    {
    // sort pills are measured bold (the chosen one is drawn bold)
    CFont* f = iView.Fonts().Font(iView.U(13), iSortChips);
    TInt x = iView.U(16);
    iChipX.AppendL(x);
    TInt n = ChipCount();
    for (TInt i = 0; i < n; i++)
        {
        x += f->TextWidthInPixels(ChipName(i)) + iView.U(iSortChips ? 28 : 24);
        iChipX.AppendL(x);            // end of chip i; next starts 8 px later
        x += iView.U(8);
        }
    TInt w = x - iView.U(8) + iView.U(16);
    TInt h = iView.U(iSortChips ? 46 : 50);
    CUiStrip* s = new (ELeave) CUiStrip(iBlocks.Count(), w, h);
    CleanupStack::PushL(s);
    iStrips.AppendL(s);
    CleanupStack::Pop(s);
    s->iScroll.SetMax(w - iView.W());
    TUiBlock& b = AddL(EBChips, h);
    b.iStrip = s;
    }

void CUiPage::StatusBlocksL(TInt aState, TInt aFeed)
    {
    if (aState == ELoadBusy)
        {
        // feeds load as grey cards (Android), lists as grey rows
        TBool cards = iType == EPageHome || iType == EPageExplore || iType == EPageSearch;
        for (TInt i = 0; i < (cards ? 3 : 7); i++)
            {
            TUiBlock& b = AddL(EBSkel, cards ? StyleHeight(EStyleCard) : iView.U(60));
            b.iArg = i;
            b.iIcon = cards ? EStyleCard : EStyleRow;
            }
        }
    else if (aState == ELoadError)
        {
        TUiBlock& b = AddL(EBError, iView.U(96));
        b.iText = TextL(iView.Model().FeedError(aFeed));
        }
    }

void CUiPage::FeedBlocksL(TInt aFeed, TBool aDetail)
    {
    MUiModel& m = iView.Model();
    const RPointerArray<CUiShelf>* shelves = NULL;
    TInt state = m.Feed(aFeed, shelves);
    if (state == ELoadNone && !iRequested && aFeed != EFeedSearch)
        {
        m.Request(aFeed, iItem, KNullDesC, 0);
        iRequested = ETrue;
        state = m.Feed(aFeed, shelves);
        }
    StatusBlocksL(state, aFeed);
    if (state != ELoadOk || !shelves) return;
    TBool first = ETrue;
    // album / playlist pages: the first song list gets the sort chips and select mode
    TBool sortable = aDetail && iType == EPageDetail && iItem &&
                     (iItem->iKind == EKindAlbum || iItem->iKind == EKindPlaylist);
    for (TInt s = 0; s < shelves->Count(); s++)
        {
        const CUiShelf* sh = (*shelves)[s];
        const RPointerArray<CUiItem>& items = sh->iItems;
        TInt n = items.Count();
        if (n == 0) continue;
        if (items[0]->iKind == EKindMood)
            {
            if (sh->iTitle->Length()) AddL(EBTitle, iView.U(46)).iText = sh->iTitle;
            for (TInt k = 0; k < n; k += 2)
                {
                TUiBlock& b = AddL(EBMoods, iView.U(52));
                b.iItem = items[k];
                b.iItem2 = k + 1 < n ? items[k + 1] : NULL;
                }
            continue;
            }
        if (sh->iStrap && sh->iStrap->Length())
            AddL(EBStrap, iView.U(20)).iText = sh->iStrap;
        TBool songsOnly = ETrue;
        for (TInt k = 0; k < n; k++)
            if (!items[k]->IsTrack()) { songsOnly = EFalse; break; }
        if (sh->iStyle == EShelfList || (songsOnly && sh->iStyle != EShelfRow))
            {
            if (aDetail && sortable && songsOnly)
                {
                sortable = EFalse;             // one sorted list per page
                if (sh->iTitle->Length() && !first) AddL(EBTitle, iView.U(46)).iText = sh->iTitle;
                if (SortBlocksL(items))
                    {
                    PrepareSortL(items);
                    SongRowsL();
                    }
                }
            else if (aDetail)
                {
                if (sh->iTitle->Length() && !first) AddL(EBTitle, iView.U(46)).iText = sh->iTitle;
                // a playlist's own videos: compact rows; search and channel pages: big cards
                TBool compact = iType == EPageDetail && iItem &&
                                (iItem->iKind == EKindAlbum || iItem->iKind == EKindPlaylist);
                for (TInt k = 0; k < n; k++)
                    ItemBlockL(items, k, compact);
                }
            else
                {
                // Home / Subscriptions: every video as a big card, like the Android app
                if (sh->iTitle->Length()) AddL(EBTitle, iView.U(46)).iText = sh->iTitle;
                for (TInt k = 0; k < n; k++)
                    ItemBlockL(items, k, EFalse);
                }
            }
        else
            {
            AddL(EBTitle, iView.U(46)).iText = sh->iTitle;
            RowL(sh);
            }
        first = EFalse;
        }
    }

void CUiPage::BuildL()
    {
    TBuf<64> b;
    switch (iType)
        {
    case EPageHome:
    case EPageExplore:
        {
        iHomeChips = EFalse;
        if (iType == EPageHome)
            {
            const RPointerArray<HBufC>* chips = NULL;
            iView.Model().Strings(EStrChips, chips);
            if (chips && chips->Count()) { iHomeChips = ETrue; ChipsL(); }
            }
        FeedBlocksL(iFeed, EFalse);
        const RPointerArray<CUiShelf>* sh = NULL;
        if (iView.Model().Feed(iFeed, sh) == ELoadOk && iView.Model().CanMore(iFeed))
            AddL(EBMore, iView.U(64));
        break;
        }
    case EPageLibrary:
        {
        ModelRowsL();
        if (iBlocks.Count()) break;
        AddL(EBTitle, iView.U(46)).iText = TextL(_L("Your library"));
        LibRowL(EActLib, ELibLiked, _L("Liked songs"), _L("On this phone"), EIcHeartOn);
        LibRowL(EActLib, ELibHistory, _L("History"), _L("Recently played"), EIcQueue);
        LibRowL(EActLib, ELibLocal, _L("On this phone"), _L("Music files"), EIcVideo);
        LibRowL(EActLib, ELibDownloads, _L("Downloads"), _L("Saved songs"), EIcDl);
        LibRowL(EActLib, ELibCached, _L("Recently played"), _L("Cached"), EIcVideo);
        AddL(EBTitle, iView.U(46)).iText = TextL(_L("Playlists"));
        LibRowL(EActLib, ELibNewPlaylist, _L("New playlist"), KNullDesC, EIcPlus);
        LibRowL(EActLib, ELibSettings, _L("Settings"), _L("Playback, text"), EIcGear);
        LibRowL(EActLib, ELibBench, _L("Scroll test"), _L("60 rows, frame stats in the log"), EIcQueue);
        AddL(EBTitle, iView.U(46)).iText = TextL(_L("About"));
        AddL(EBText, iView.U(80)).iText = TextL(_L("RetroTube. Unofficial YouTube client. "
                                                   "The library here stays on this phone; sign-in is optional."));
        break;
        }
    case EPageSettings:
        {
        ModelRowsL();
        if (iBlocks.Count()) break;
        TUiBlock& h = AddL(EBListHead, iView.U(72));
        h.iText = TextL(Title());
        MUiModel& m = iView.Model();
        AddL(EBTitle, iView.U(46)).iText = TextL(_L("Text"));
        LibRowL(EActSetting, ESetRomanize, _L("Romanise titles"),
                m.Setting(ESetRomanize) ? _L("On: Indic scripts in Latin letters") : _L("Off"), EIcVideo);
        AddL(EBTitle, iView.U(46)).iText = TextL(_L("Playback"));
        LibRowL(EActSetting, ESetAutoplay, _L("Autoplay"),
                m.Setting(ESetAutoplay) ? _L("On: the next video plays at the end") : _L("Off"), EIcQueue);
        LibRowL(EActSetting, ESetHighQuality, _L("High quality"),
                m.Setting(ESetHighQuality) ? _L("On") : _L("Off"), EIcGear);
        AddL(EBTitle, iView.U(46)).iText = TextL(_L("App"));
        LibRowL(EActSetting, KSetBench, _L("Scroll test"), _L("60 rows, frame stats in the log"), EIcQueue);
        LibRowL(EActSetting, KSetExit, _L("Exit"), _L("Close RetroTube"), EIcClose);
        break;
        }
    case EPageSearch:
        {
        ChipsL();
        if (!iQuery || iQuery->Length() == 0)
            {
            AddL(EBText, iView.U(60)).iText = TextL(_L("Tap the search field to type."));
            const RPointerArray<HBufC>* rec = NULL;
            iView.Model().Strings(EStrRecent, rec);
            if (rec && rec->Count())
                {
                AddL(EBTitle, iView.U(46)).iText = TextL(_L("Recent searches"));
                StringRowsL(EStrRecent, 10);
                }
            break;
            }
        StringRowsL(EStrSuggest, 4);
        FeedBlocksL(EFeedSearch, ETrue);
        {
        const RPointerArray<CUiShelf>* sh = NULL;
        if (iView.Model().Feed(EFeedSearch, sh) == ELoadOk && iView.Model().CanMore(EFeedSearch))
            AddL(EBMore, iView.U(64));
        }
        break;
        }
    case EPageDetail:
        {
        AddL(EBHeader, iView.U(236));
        FeedBlocksL(EFeedDetail, ETrue);
        // long playlists come in pages
        MUiModel& m = iView.Model();
        const RPointerArray<CUiShelf>* sh = NULL;
        TBool waiting = iYtLiked && (iSort == ESortRecent || iSort == ESortOldest) && iSortLoaded;
        if (m.Feed(EFeedDetail, sh) == ELoadOk && !waiting && (m.CanMore(EFeedDetail) || m.MoreBusy(EFeedDetail)))
            AddL(EBMore, iView.U(64));
        break;
        }
    case EPageList:
        {
        TBool songs = iOwn.Count() > 0 && iOwn[0]->IsTrack();
        TUiBlock& h = AddL(EBListHead, iView.U(songs ? 116 : 72));
        h.iArg = songs ? 1 : 0;             // 1: the card header
        h.iText = iTitle;
        if (iSub) h.iText2 = iSub;
        else if (iOwn.Count() == 0 || iOwn[0]->IsTrack()) { Songs(iOwn.Count(), b); h.iText2 = TextL(b); }
        if (iOwn.Count() == 0) AddL(EBText, iView.U(60)).iText = iEmpty ? iEmpty : TextL(_L("Nothing here yet."));
        if (songs)
            {
            if (SortBlocksL(iOwn))
                {
                PrepareSortL(iOwn);
                SongRowsL();
                }
            break;
            }
        for (TInt k = 0; k < iOwn.Count(); k++)
            ItemBlockL(iOwn, k, ETrue);
        break;
        }
    default:
        break;
        }
    }

// ------------------------------------------------------------------ sort + select (track lists)
TBool CUiPage::LikedPage() const
    {
    return iYtLiked || (iType == EPageList && iKey == KListKeyLiked);
    }

const TDesC& CUiPage::SortName(TInt i) const
    {
    _LIT(KRecent, "Recently liked"); _LIT(KDefault, "Default"); _LIT(KOldest, "Oldest");
    _LIT(KTitle, "Title"); _LIT(KArtist, "Artist"); _LIT(KAlbum, "Album"); _LIT(KTime, "Time");
    switch (i)
        {
        case ESortRecent: return LikedPage() ? KRecent() : KDefault();
        case ESortOldest: return KOldest;
        case ESortTitle: return KTitle;
        case ESortArtist: return KArtist;
        case ESortAlbum: return KAlbum;
        default: return KTime;
        }
    }

const TDesC& CUiPage::ActName(TInt aI) const
    {
    _LIT(KSelect, "Select"); _LIT(KDone, "Done"); _LIT(KDlAll, "Download all");
    if (aI == 0) return iSelect ? KDone() : KSelect();
    return KDlAll;
    }

// the outline pills under the sort chips (Select, Download all)
void CUiPage::ActPill(TInt aI, TInt& aX1, TInt& aX2)
    {
    CFont* f = iView.Fonts().Font(iView.U(13), EFalse);
    TInt x = iView.U(16);
    for (TInt j = 0; j <= aI; j++)
        {
        TInt pw = f->TextWidthInPixels(ActName(j)) + iView.U(28);
        if (j == aI) { aX1 = x; aX2 = x + pw; return; }
        x += pw + iView.U(8);
        }
    }

// sort chips + action pills; EFalse when the rows must wait (Liked music still loading)
TBool CUiPage::SortBlocksL(const RPointerArray<CUiItem>& aSrc)
    {
    if (!iSortLoaded)
        {
        iSort = iView.Model().Setting(LikedPage() ? ESetSortLiked : ESetSortOther);
        if (iSort < 0 || iSort >= ESortCount) iSort = ESortRecent;
        iSortLoaded = ETrue;
        }
    iSortable = ETrue;
    iSortChips = ETrue;
    ChipsL();
    AddL(EBActions, iView.U(46));
    if (!iYtLiked) return ETrue;
    // the account sends Liked music oldest first, in pages: a time order needs all of it
    MUiModel& m = iView.Model();
    TInt n = aSrc.Count();
    TBool more = n < KMaxLikes && (m.CanMore(EFeedDetail) || m.MoreBusy(EFeedDetail));
    if (more && (iSort == ESortRecent || iSort == ESortOldest))
        {
        if (m.CanMore(EFeedDetail)) m.More(EFeedDetail);
        TBuf<48> t;
        t.Format(_L("Loading your likes... %d"), n);
        AddL(EBText, iView.U(60)).iText = TextL(t);
        return EFalse;
        }
    if (!more && n != iLoggedN && n > 0)
        {
        iLoggedN = n;
        TPtrC f = aSrc[0]->iTitle->Left(40), l = aSrc[n - 1]->iTitle->Left(40);
        UiLog(_L("liked order: %d items first=%S last=%S"), n, &f, &l);
        }
    return ETrue;
    }

static const TDesC& ArtistOf(const CUiItem* aIt)
    {
    return aIt->iArtist->Length() ? *aIt->iArtist : *aIt->iSub;
    }

static TInt SortCmp(TInt aSort, const CUiItem* a, const CUiItem* b)
    {
    switch (aSort)
        {
        case ESortTitle: return a->iTitle->CompareF(*b->iTitle);
        case ESortArtist: return ArtistOf(a).CompareF(ArtistOf(b));
        case ESortAlbum:
            {
            // songs without an album go last
            TBool ea = a->iAlbum->Length() == 0, eb = b->iAlbum->Length() == 0;
            if (ea != eb) return ea ? 1 : -1;
            return a->iAlbum->CompareF(*b->iAlbum);
            }
        default: return a->iDurSecs - b->iDurSecs;
        }
    }

// iOrder for iSort: a stable merge sort (insertion sort on runs of 8, then merges)
void CUiPage::SortL(const RPointerArray<CUiItem>& aSrc)
    {
    TInt n = aSrc.Count();
    iOrder.Reset();
    iOrder.ReserveL(n);
    TBool reverse = (iSort == ESortRecent && iYtLiked) || (iSort == ESortOldest && !iYtLiked);
    for (TInt k = 0; k < n; k++) iOrder.AppendL(reverse ? n - 1 - k : k);
    if (iSort == ESortRecent || iSort == ESortOldest || n < 2) return;
    TInt64 t0 = UiNowUs();
    TInt* a = &iOrder[0];
    TInt* tmp = (TInt*)User::AllocL(n * sizeof(TInt));
    const TInt KRun = 8;
    for (TInt r = 0; r < n; r += KRun)
        {
        TInt e = Min(n, r + KRun);
        for (TInt i = r + 1; i < e; i++)
            {
            TInt v = a[i], j = i;
            while (j > r && SortCmp(iSort, aSrc[a[j - 1]], aSrc[v]) > 0) { a[j] = a[j - 1]; j--; }
            a[j] = v;
            }
        }
    TInt* src = a;
    TInt* dst = tmp;
    for (TInt w = KRun; w < n; w *= 2)
        {
        for (TInt lo = 0; lo < n; lo += 2 * w)
            {
            TInt mid = Min(n, lo + w), hi = Min(n, lo + 2 * w);
            TInt i = lo, j = mid, k = lo;
            // already in order: copy (early exit for sorted input)
            if (mid < hi && SortCmp(iSort, aSrc[src[mid - 1]], aSrc[src[mid]]) <= 0)
                {
                Mem::Copy(dst + lo, src + lo, (hi - lo) * sizeof(TInt));
                continue;
                }
            while (i < mid && j < hi)
                dst[k++] = SortCmp(iSort, aSrc[src[j]], aSrc[src[i]]) < 0 ? src[j++] : src[i++];
            while (i < mid) dst[k++] = src[i++];
            while (j < hi) dst[k++] = src[j++];
            }
        TInt* t = src; src = dst; dst = t;
        }
    if (src != a) Mem::Copy(a, src, n * sizeof(TInt));
    User::Free(tmp);
    UiLog(_L("sort %d: %d songs in %d ms"), iSort, n, (TInt)((UiNowUs() - t0) / 1000));
    }

// iSorted (view order) from aSrc; the order is made again only when something changed
void CUiPage::PrepareSortL(const RPointerArray<CUiItem>& aSrc)
    {
    TInt n = aSrc.Count();
    const CUiItem* first = n ? aSrc[0] : NULL;
    // same list, maybe grown at the end (Liked music pages): selection and order stay
    TBool same = &aSrc == iSortSrc && first == iSortFirst && n >= iSortSrcN &&
                 (iSortSrcN == 0 || aSrc[iSortSrcN - 1] == iSortLast);
    if (!same)
        {
        iSel.Reset();
        iSelN = 0;
        iSortDone = -1;
        }
    while (iSel.Count() < n) iSel.AppendL(0);
    if (iSortDone != iSort || n != iSortSrcN || iOrder.Count() != n)
        {
        iSortSrc = NULL;              // a leave in SortL leaves no half-made order behind
        SortL(aSrc);
        }
    iSortSrc = &aSrc;
    iSortFirst = first;
    iSortLast = n ? aSrc[n - 1] : NULL;
    iSortSrcN = n;
    iSortDone = iSort;
    iSorted.Reset();
    iSorted.ReserveL(n);
    for (TInt k = 0; k < n; k++) iSorted.AppendL(aSrc[iOrder[k]]);   // the same pointers (not owned)
    }

void CUiPage::SongRowsL()
    {
    for (TInt k = 0; k < iSorted.Count(); k++)
        {
        TUiBlock& r = ItemBlockL(iSorted, k, ETrue);
        r.iAct = 1;                   // selectable
        r.iArg = iOrder[k];           // selection index (source order)
        }
    }

TRect CUiPage::SelBar() const
    {
    TInt w = iView.W();
    TInt y2 = iArea.iBr.iY - iView.U(10);
    return TRect(iView.U(12), y2 - iView.U(54), w - iView.U(12), y2);
    }

// tap zones of the select bar: [x1, aQ2) queue, [aQ2, aP2) playlist, [aD1, x2) download
void CUiPage::SelZones(TInt& aQ2, TInt& aP2, TInt& aD1)
    {
    TRect r = SelBar();
    TBuf<24> dl;
    dl.Format(_L("Download %d"), iSelN);
    TInt qw = iView.Fonts().Font(iView.U(14), ETrue)->TextWidthInPixels(_L("+ Queue"));
    TInt dw = iView.Fonts().Font(iView.U(14), ETrue)->TextWidthInPixels(dl) + iView.U(32);
    aQ2 = r.iTl.iX + iView.U(20) + qw + iView.U(11);
    aD1 = r.iBr.iX - iView.U(7) - dw;
    aP2 = aD1;
    }

void CUiPage::DrawSelBar(TUiPainter& aP)
    {
    TRect r = SelBar();
    TInt rad = iView.U(27);
    aP.RRect(r.iTl.iX, r.iTl.iY, r.iBr.iX, r.iBr.iY, rad, 0x3A3A3A);
    aP.RRect(r.iTl.iX + 1, r.iTl.iY + 1, r.iBr.iX - 1, r.iBr.iY - 1, rad - 1, 0x232323);
    TInt q2, p2, d1;
    SelZones(q2, p2, d1);
    TInt ty = r.iTl.iY + (r.Height() - iView.U(16)) / 2;
    aP.Text(r.iTl.iX + iView.U(20), ty, _L("+ Queue"), KUiFg, iView.U(14), ETrue);
    aP.TextFit(q2 + iView.U(11), ty, _L("+ Playlist"), KUiFg, iView.U(14), Max(0, d1 - q2 - iView.U(16)), ETrue);
    TBuf<24> dl;
    dl.Format(_L("Download %d"), iSelN);
    TInt py1 = r.iTl.iY + iView.U(7), py2 = r.iBr.iY - iView.U(7);
    aP.RRect(d1, py1, r.iBr.iX - iView.U(7), py2, (py2 - py1) / 2, iSelN ? KUiGreen : 0x3A3A3A);
    aP.TextCentre((d1 + r.iBr.iX - iView.U(7)) / 2, ty, dl, 0x0A0A0A, iView.U(14), ETrue);
    }

void CUiPage::SetSelect(TBool aOn)
    {
    if (aOn == iSelect) return;
    iSelect = aOn;
    for (TInt i = 0; i < iSel.Count(); i++) iSel[i] = 0;
    iSelN = 0;
    iTiles->InvalidateAll();        // rows get / lose their check circles
    UpdateMax();
    iView.ChromeChanged();          // the top bar shows the count
    }

TBool CUiPage::LeaveSelect()
    {
    if (!iSelect) return EFalse;
    SetSelect(EFalse);
    return ETrue;
    }

void CUiPage::ToggleRow(TInt aSrc)
    {
    if (aSrc < 0 || aSrc >= iSel.Count()) return;
    iSel[aSrc] = iSel[aSrc] ? 0 : 1;
    iSelN += iSel[aSrc] ? 1 : -1;
    for (TInt i = 0; i < iBlocks.Count(); i++)
        {
        const TUiBlock& b = iBlocks[i];
        if (b.iKind == EBItem && b.iAct == 1 && b.iArg == aSrc) { iTiles->Invalidate(b.iY, b.iY + b.iH); break; }
        }
    iView.ChromeChanged();
    }

void CUiPage::SelectAll(TBool aOn)
    {
    iSelN = 0;
    for (TInt i = 0; i < iSel.Count(); i++) { iSel[i] = aOn ? 1 : 0; if (aOn) iSelN++; }
    iTiles->InvalidateAll();
    iView.ChromeChanged();
    }

void CUiPage::BulkAction(TInt aOp)
    {
    CUiView& view = iView;
    if (aOp == KBulkAll)
        {
        if (iSorted.Count()) view.Model().Bulk(EBulkDownload, iSorted);
        return;
        }
    RPointerArray<CUiItem> picked;       // pointers only (not owned)
    TInt err = KErrNone;
    for (TInt k = 0; k < iSorted.Count() && err == KErrNone; k++)
        if (iOrder[k] < iSel.Count() && iSel[iOrder[k]]) err = picked.Append(iSorted[k]);
    if (err != KErrNone) { picked.Close(); view.Toast(_L("Out of memory")); return; }
    if (picked.Count() == 0) { picked.Close(); view.Toast(_L("Tap videos to select them first")); return; }
    SetSelect(EFalse);
    view.Model().Bulk(aOp, picked);      // may show a dialog or replace this list's items
    picked.Close();
    }

// list page header: a tinted card with the art, title, count and play / shuffle
void CUiPage::DrawCardHead(TUiPainter& aP, const TUiBlock& aB)
    {
    TInt w = iView.W(), y = aB.iY;
    aP.RRect(iView.U(12), y + iView.U(4), w - iView.U(12), y + iView.U(112), iView.U(18), KUiCardTint);
    TInt a = iView.U(74), ax = iView.U(24), ay = y + iView.U(21);
    if (LikedPage())
        {
        aP.RRect(ax, ay, ax + a, ay + a, iView.U(12), 0x2E6B55);
        aP.Icon(EIcHeartOn, ax + a / 2, ay + a / 2, iView.U(34), KUiFg);
        }
    else if (iSorted.Count())
        iView.Art(aP, iSorted[0], ax, ay, a);
    else
        iView.Art(aP, NULL, ax, ay, a);
    TInt tx = ax + a + iView.U(14);
    if (aB.iText) aP.TextFit(tx, y + iView.U(18), *aB.iText, KUiFg, iView.U(20), w - tx - iView.U(24), ETrue);
    if (aB.iText2) aP.TextFit(tx, y + iView.U(46), *aB.iText2, 0xB5CFC5, iView.U(13), w - tx - iView.U(24));
    if (Tracks())
        {
        DrawRoundBtn(aP, w - iView.U(48), y + iView.U(80), iView.U(44), EIcPlay, ETrue);
        DrawRoundBtn(aP, w - iView.U(100), y + iView.U(80), iView.U(36), EIcShuffle, EFalse);
        }
    }

const RPointerArray<CUiItem>* CUiPage::Tracks() const
    {
    if (iSortable) return iSorted.Count() ? &iSorted : NULL;
    if (iType == EPageList) return (iOwn.Count() && !iOwn[0]->IsTrack()) ? NULL : &iOwn;
    for (TInt i = 0; i < iBlocks.Count(); i++)
        if (iBlocks[i].iKind == EBItem && iBlocks[i].iList && iBlocks[i].iItem->IsTrack())
            return iBlocks[i].iList;
    return NULL;
    }

TInt CUiPage::ViewH() const
    {
    return iView.ContentRect().Height();
    }

void CUiPage::UpdateMax()
    {
    // select mode: room for the floating action bar under the last row
    iScroll.SetMax(iTotal + iView.U(iSelect ? 88 : 12) - ViewH());
    }

// ------------------------------------------------------------------ painting
void CUiPage::PaintContent(TUiPainter& aP, TInt aY0, TInt aY1)
    {
    for (TInt i = 0; i < iBlocks.Count(); i++)
        {
        const TUiBlock& b = iBlocks[i];
        if (b.iY >= aY1) break;
        if (b.iY + b.iH <= aY0) continue;
        DrawBlock(aP, b);
        }
    }

void CUiPage::TileBegin(TBool aFetchThumbs)
    {
    HB_STAGE("tile paint");
    iView.BeginThumbScope(aFetchThumbs);
    }

TBool CUiPage::TileEnd()
    {
    TBool missed = iView.ThumbMissed();
    iView.SetThumbFetch(ETrue);
    return missed;
    }

void CUiPage::DrawRoundBtn(TUiPainter& aP, TInt cx, TInt cy, TInt aSize, TInt aIcon, TBool aFilled)
    {
    if (aFilled)
        {
        aP.Circle(cx, cy, aSize / 2, KUiFg);
        aP.Icon(aIcon, cx + (aIcon == EIcPlay ? aSize * 4 / 100 : 0), cy, aSize * 42 / 100, 0x111111);
        }
    else
        {
        aP.Circle(cx, cy, aSize / 2, KUiChip);
        aP.Icon(aIcon, cx, cy, aSize / 2, KUiFg);
        }
    }

TInt CUiPage::ItemStyle(const CUiItem* aIt, TBool aCompact) const
    {
    if (!aIt) return EStyleRow;
    switch (aIt->iKind)
        {
    case EKindArtist:
        return EStyleChannel;
    case EKindVideo:
    case EKindSong:
    case EKindPlaylist:
    case EKindAlbum:
        return aCompact ? EStyleCompact : EStyleCard;
    default:
        return EStyleRow;
        }
    }

TInt CUiPage::StyleHeight(TInt aStyle) const
    {
    switch (aStyle)
        {
    case EStyleCard: return iView.W() * 9 / 16 + iView.U(98);
    case EStyleCompact: return iView.U(100);
    case EStyleChannel: return iView.U(96);
    default: return iView.U(60);
        }
    }

TUiBlock& CUiPage::ItemBlockL(const RPointerArray<CUiItem>& aList, TInt aK, TBool aCompact)
    {
    TInt st = ItemStyle(aList[aK], aCompact);
    TUiBlock& b = AddL(EBItem, StyleHeight(st));
    b.iItem = aList[aK]; b.iList = &aList; b.iIndex = aK;
    b.iIcon = st;
    return b;
    }

TBool CUiPage::IsPlaying(const CUiItem& aIt)
    {
    const CUiItem* cur = iView.Model().Current();
    return cur && aIt.iId->Length() > 0 && *cur->iId == *aIt.iId;
    }

// the dark label on a thumbnail's bottom right corner: duration, LIVE, Upcoming, Playlist
void CUiPage::Badge(TUiPainter& aP, const CUiItem& aIt, TInt x2, TInt y2)
    {
    TBuf<24> t;
    TUint32 bg = 0x000000;
    if (aIt.iBadge) t.Copy(aIt.iBadge->Left(20));
    else if (aIt.iDurSecs > 0) UiFmtTime(aIt.iDurSecs, t);
    else if (aIt.iKind == EKindPlaylist || aIt.iKind == EKindAlbum) t.Copy(_L("Playlist"));
    if (!t.Length()) return;
    _LIT(KLive, "LIVE");
    if (t == KLive) bg = 0xCC0000;
    TInt sz = iView.U(12);
    TInt tw = aP.Width(t, sz, ETrue);
    TInt pad = iView.U(4);
    TInt ico = (aIt.iKind == EKindPlaylist || aIt.iKind == EKindAlbum) ? iView.U(16) : 0;
    TInt x1 = x2 - tw - 2 * pad - ico, y1 = y2 - iView.U(18);
    aP.RRect(x1, y1, x2, y2, iView.U(4), bg);
    if (ico) aP.Icon(EIcQueue, x1 + pad + ico / 2 - iView.U(1), (y1 + y2) / 2, iView.U(11), 0xFFFFFF);
    aP.Text(x1 + pad + ico, y1 + iView.U(2), t, 0xFFFFFF, sz, ETrue);
    }

// Android home feed card: full width 16:9 thumbnail, then the channel picture, a
// two line title, "channel . views . age" and the vertical menu dots
void CUiPage::DrawCard(TUiPainter& aP, const CUiItem& aIt, TInt y, TInt /*bh*/)
    {
    TInt w = iView.W();
    TInt th = w * 9 / 16;
    TBool playlist = aIt.iKind == EKindPlaylist || aIt.iKind == EKindAlbum;
    if (playlist)
        {
        // the stacked look of a playlist: two thinner bars above the picture
        aP.Rect(iView.U(28), y + iView.U(2), w - iView.U(28), y + iView.U(5), 0x3A3A3A);
        aP.Rect(iView.U(18), y + iView.U(6), w - iView.U(18), y + iView.U(9), 0x555555);
        TInt pw = w - iView.U(12) * 2;
        iView.ArtWide(aP, &aIt, iView.U(12), y + iView.U(10), pw, iView.U(8), KUiBg);
        Badge(aP, aIt, w - iView.U(20), y + iView.U(10) + pw * 9 / 16 - iView.U(8));
        th = iView.U(10) + pw * 9 / 16;
        }
    else
        {
        iView.ArtWide(aP, &aIt, 0, y, w);
        Badge(aP, aIt, w - iView.U(8), y + th - iView.U(8));
        if (IsPlaying(aIt)) aP.Rect(0, y + th - iView.U(3), w, y + th, KUiRed);
        }
    TInt ty = y + th + iView.U(12);
    TInt d = iView.U(36);
    if (!playlist)
        iView.Avatar(aP, aIt.iAvatar, *aIt.iArtist, iView.U(12), ty, d);
    TInt tx = playlist ? iView.U(12) : iView.U(12) + d + iView.U(12);
    TInt tw = w - tx - iView.U(40);
    TUint32 tc = IsPlaying(aIt) ? KUiAcc : KUiFg;
    TInt lines = aP.Wrap(*aIt.iTitle, tx, ty, tw, iView.U(15), tc, 2, EFalse, iView.U(20), ETrue);
    if (lines < 1) lines = 1;
    TBuf<200> sub;
    if (aIt.iSub->Length()) sub.Copy(aIt.iSub->Left(160));
    else if (aIt.iArtist->Length()) sub.Copy(aIt.iArtist->Left(120));
    aP.TextFit(tx, ty + lines * iView.U(20) + iView.U(4), sub, KUiSub, iView.U(12), tw);
    aP.Icon(EIcMore, w - iView.U(20), ty + iView.U(10), iView.U(16), KUiFg);
    }

// Android library / playlist row: a 16:9 picture with rounded corners on the left,
// the title on two lines and the details under it
void CUiPage::DrawCompact(TUiPainter& aP, const CUiItem& aIt, TInt y, TInt bh, TInt aSel)
    {
    TInt w = iView.W();
    TInt x0 = iView.U(12);
    if (aSel >= 0)
        {
        if (aSel) aP.Rect(0, y, w, y + bh, KUiSelTint);
        TInt cx = iView.U(24), cy = y + bh / 2, r = iView.U(11);
        if (aSel)
            {
            aP.Circle(cx, cy, r, KUiFg);
            TPoint tick[3] = { TPoint(cx - r * 45 / 100, cy + r / 20), TPoint(cx - r / 10, cy + r * 40 / 100),
                               TPoint(cx + r * 48 / 100, cy - r * 35 / 100) };
            aP.Lines(tick, 3, 0x0F0F0F, Max(2, iView.U(3)));
            }
        else
            aP.Ring(cx, cy, r, 0x555555, Max(2, iView.U(2)));
        x0 = iView.U(44);
        }
    TInt aw = iView.U(aSel >= 0 ? 128 : 152);
    TInt ah = aw * 9 / 16;
    TInt ay = y + (bh - ah) / 2;
    TUint32 bg = aSel > 0 ? KUiSelTint : KUiBg;
    iView.ArtWide(aP, &aIt, x0, ay, aw, iView.U(8), bg);
    Badge(aP, aIt, x0 + aw - iView.U(4), ay + ah - iView.U(4));
    if (IsPlaying(aIt)) aP.Rect(x0 + iView.U(2), ay + ah - iView.U(3), x0 + aw - iView.U(2), ay + ah, KUiRed);
    TInt tx = x0 + aw + iView.U(12);
    TInt tw = w - tx - iView.U(aSel >= 0 ? 12 : 36);
    TInt ty = ay;
    TUint32 tc = IsPlaying(aIt) ? KUiAcc : KUiFg;
    TInt lines = aP.Wrap(*aIt.iTitle, tx, ty, tw, iView.U(14), tc, 2, EFalse, iView.U(19), ETrue);
    if (lines < 1) lines = 1;
    TInt sy = ty + lines * iView.U(19) + iView.U(4);
    // saved for offline (done: green; still loading: grey)
    TInt dm = iSortable && aIt.IsTrack() ? iView.Model().DownloadMark(aIt) : 0;
    TInt sx = tx;
    if (dm)
        {
        aP.Icon(EIcDl, sx + iView.U(6), sy + iView.U(7), iView.U(13), dm == 2 ? KUiGreen : KUiSub);
        sx += iView.U(16);
        }
    TBuf<200> sub;
    if (aIt.iSub->Length()) sub.Copy(aIt.iSub->Left(160));
    else if (aIt.iArtist->Length()) sub.Copy(aIt.iArtist->Left(120));
    else if (!aIt.IsTrack()) sub.Copy(KindName(aIt.iKind));
    // the details may take two short lines when the title used one
    if (lines == 1)
        aP.Wrap(sub, sx, sy, tw - (sx - tx), iView.U(12), KUiSub, 2, EFalse, iView.U(17), ETrue);
    else
        aP.TextFit(sx, sy, sub, KUiSub, iView.U(12), tw - (sx - tx));
    if (aSel < 0) aP.Icon(EIcMore, w - iView.U(18), ty + iView.U(10), iView.U(16), KUiFg);
    }

// a channel in a list: a large round picture, the name and the details
void CUiPage::DrawChannel(TUiPainter& aP, const CUiItem& aIt, TInt y, TInt bh)
    {
    TInt w = iView.W();
    TInt d = iView.U(72);
    TInt col = iView.U(152);              // centred in the column the compact rows use for pictures
    TInt ax = iView.U(12) + (col - d) / 2;
    const TDesC8* url = aIt.iAvatar ? aIt.iAvatar : aIt.iThumb;
    iView.Avatar(aP, url, *aIt.iTitle, ax, y + (bh - d) / 2, d);
    TInt tx = iView.U(12) + col + iView.U(12);
    TInt tw = w - tx - iView.U(16);
    TInt ty = y + bh / 2 - iView.U(20);
    aP.TextFit(tx, ty, *aIt.iTitle, KUiFg, iView.U(15), tw);
    TBuf<200> sub;
    if (aIt.iSub->Length()) sub.Copy(aIt.iSub->Left(160));
    else sub.Copy(KindName(aIt.iKind));
    aP.Wrap(sub, tx, ty + iView.U(22), tw, iView.U(12), KUiSub, 2, EFalse, iView.U(17), ETrue);
    }

void CUiPage::DrawItem(TUiPainter& aP, const CUiItem& aIt, TInt y, TInt bh, TInt aSel)
    {
    TInt w = iView.W();
    const CUiItem* cur = iView.Model().Current();
    TBool playing = cur && *cur->iId == *aIt.iId && aIt.iId->Length() > 0;
    TInt a = iView.U(48);
    TInt x0 = iView.U(16);
    if (aSel >= 0)
        {
        // select mode: a check circle on the left, chosen rows tinted green fading to the background
        if (aSel)
            for (TInt k = 0; k < 6; k++)
                aP.Rect(w * k / 6, y, w * (k + 1) / 6, y + bh, UiBlend(KUiSelTint, KUiBg, k * 170));
        TInt cx = iView.U(28), cy = y + bh / 2, r = iView.U(11);
        if (aSel)
            {
            aP.Circle(cx, cy, r, KUiGreen);
            TPoint tick[3] = { TPoint(cx - r * 45 / 100, cy + r / 20), TPoint(cx - r / 10, cy + r * 40 / 100),
                               TPoint(cx + r * 48 / 100, cy - r * 35 / 100) };
            aP.Lines(tick, 3, 0x0A1F16, Max(2, iView.U(3)));
            }
        else
            aP.Ring(cx, cy, r, 0x555555, Max(2, iView.U(2)));
        x0 = iView.U(50);
        }
    iView.Art(aP, &aIt, x0, y + (bh - a) / 2, a, aIt.iKind != EKindArtist);
    TInt tx = x0 + a + iView.U(12);
    TInt tw = w - tx - iView.U(aSel >= 0 ? 16 : 44);
    aP.TextFit(tx, y + (bh - iView.U(36)) / 2, *aIt.iTitle, playing ? KUiAcc : KUiFg, iView.U(15), tw);
    // saved for offline (download done: green; still loading: grey)
    TInt dm = iSortable && aIt.IsTrack() ? iView.Model().DownloadMark(aIt) : 0;
    if (dm)
        {
        aP.Icon(EIcDl, tx + iView.U(6), y + (bh - iView.U(36)) / 2 + iView.U(29), iView.U(13), dm == 2 ? KUiGreen : KUiSub);
        tx += iView.U(16);
        tw -= iView.U(16);
        }
    TBuf<200> sub;
    if (aIt.iSub->Length()) sub.Copy(aIt.iSub->Left(120));
    else if (aIt.iArtist->Length()) sub.Copy(aIt.iArtist->Left(120));
    if (sub.Length() == 0 && !aIt.IsTrack()) sub.Copy(KindName(aIt.iKind));
    if (aIt.iDurSecs > 0)
        {
        TBuf<16> d;
        UiFmtTime(aIt.iDurSecs, d);
        if (sub.Length()) sub.Append(KSep);
        sub.Append(d);
        }
    aP.TextFit(tx, y + (bh - iView.U(36)) / 2 + iView.U(21), sub, KUiSub, iView.U(12), tw);
    if (aSel < 0) aP.Icon(EIcMore, w - iView.U(24), y + bh / 2, iView.U(18), KUiSub);
    }

void CUiPage::DrawBlock(TUiPainter& aP, const TUiBlock& aB)
    {
    TInt w = iView.W();
    TInt y = aB.iY;
    TInt bh = aB.iH;
    switch (aB.iKind)
        {
    case EBTitle:
        {
        TInt tw = w - iView.U(32);
        if (aB.iShelf)
            {
            _LIT(KMore, "More");
            TInt mw = aP.Width(KMore, iView.U(12)) + iView.U(24);
            aP.Frame(w - iView.U(16) - mw, y + iView.U(10), w - iView.U(16), y + iView.U(36), 0x3A3A3A);
            aP.Text(w - iView.U(16) - mw + iView.U(12), y + iView.U(16), KMore, KUiFg, iView.U(12));
            tw -= mw + iView.U(8);
            }
        if (aB.iText) aP.TextFit(iView.U(16), y + iView.U(10), *aB.iText, KUiFg, iView.U(22), tw, ETrue);
        break;
        }
    case EBStrap:
        {
        TBuf<80> t;
        t.Copy(aB.iText->Left(80));
        t.UpperCase();
        aP.TextFit(iView.U(16), y + iView.U(4), t, KUiSub, iView.U(12), w - iView.U(32));
        break;
        }
    case EBText:
        aP.Wrap(*aB.iText, iView.U(16), y + iView.U(12), w - iView.U(32), iView.U(14), KUiSub, 3, EFalse, 0, ETrue);
        break;
    case EBError:
        {
        aP.Wrap(*aB.iText, iView.U(16), y + iView.U(8), w - iView.U(32), iView.U(14), KUiErr, 2, EFalse, 0, ETrue);
        TInt bx = iView.U(16);
        aP.RRect(bx, y + iView.U(52), bx + iView.U(96), y + iView.U(86), iView.U(17), KUiChip);
        aP.Text(bx + iView.U(28), y + iView.U(61), _L("Retry"), KUiFg, iView.U(14), ETrue);
        break;
        }
    case EBItem:
        {
        TInt sel = iSelect && aB.iAct == 1 && aB.iArg < iSel.Count() ? iSel[aB.iArg] : -1;
        switch (aB.iIcon)
            {
        case EStyleCard: DrawCard(aP, *aB.iItem, y, bh); break;
        case EStyleCompact: DrawCompact(aP, *aB.iItem, y, bh, sel); break;
        case EStyleChannel: DrawChannel(aP, *aB.iItem, y, bh); break;
        default: DrawItem(aP, *aB.iItem, y, bh, sel); break;
            }
        break;
        }
    case EBActions:
        for (TInt i = 0; i < 2; i++)
            {
            TInt x1, x2;
            ActPill(i, x1, x2);
            TInt py1 = y + iView.U(6), py2 = y + iView.U(38);
            TBool on = i == 0 && iSelect;
            aP.RRect(x1, py1, x2, py2, iView.U(16), on ? KUiGreen : 0x3A3A3A);
            if (!on) aP.RRect(x1 + 1, py1 + 1, x2 - 1, py2 - 1, iView.U(16) - 1, KUiBg);
            aP.TextCentre((x1 + x2) / 2, py1 + (py2 - py1 - iView.U(15)) / 2, ActName(i), on ? 0x0A0A0A : KUiFg, iView.U(13), on);
            }
        break;
    case EBRecent:
        aP.Icon(aB.iIcon, iView.U(32), y + bh / 2, iView.U(18), KUiSub);
        aP.TextFit(iView.U(60), y + (bh - iView.U(16)) / 2, *aB.iText, KUiFg, iView.U(15), w - iView.U(76));
        break;
    case EBMore:
        {
        _LIT(KMore, "Load more");
        _LIT(KBusy, "Loading...");
        if (iFeed >= 0 && iView.Model().MoreBusy(iFeed))
            {
            aP.TextCentre(w / 2, y + iView.U(23), KBusy, KUiSub, iView.U(14));
            break;
            }
        TInt mw = aP.Width(KMore, iView.U(14)) + iView.U(40);
        TInt bx = (w - mw) / 2;
        aP.RRect(bx, y + iView.U(14), bx + mw, y + iView.U(50), iView.U(18), KUiChip);
        aP.TextCentre(w / 2, y + iView.U(23), KMore, KUiFg, iView.U(14));
        break;
        }
    case EBSkel:
        {
        TInt d = aB.iArg;
        if (aB.iIcon == EStyleCard)
            {
            TInt th = w * 9 / 16;
            aP.Rect(0, y, w, y + th, KUiChip);
            aP.Circle(iView.U(30), y + th + iView.U(30), iView.U(18), KUiChip);
            aP.RRect(iView.U(60), y + th + iView.U(14), w - iView.U(40 + 20 * (d % 3)), y + th + iView.U(28), iView.U(4), KUiChip);
            aP.RRect(iView.U(60), y + th + iView.U(38), w - iView.U(150 + 14 * (d % 2)), y + th + iView.U(50), iView.U(4), KUiChip);
            break;
            }
        aP.RRect(iView.U(16), y + iView.U(6), iView.U(64), y + iView.U(54), iView.U(4), KUiCard2);
        aP.RRect(iView.U(76), y + iView.U(14), w - iView.U(60 + 18 * (d % 3)), y + iView.U(26), iView.U(5), KUiChip);
        aP.RRect(iView.U(76), y + iView.U(34), w - iView.U(140 + 14 * (d % 2)), y + iView.U(44), iView.U(5), KUiCard2);
        break;
        }
    case EBLib:
        {
        aP.RRect(iView.U(16), y + iView.U(8), iView.U(64), y + iView.U(56), iView.U(4), KUiChip);
        aP.Icon(aB.iIcon, iView.U(40), y + iView.U(32), iView.U(22), aB.iArg == ELibLiked && aB.iAct == EActLib ? KUiAcc : KUiFg);
        aP.TextFit(iView.U(78), y + iView.U(12), *aB.iText, KUiFg, iView.U(16), w - iView.U(100));
        if (aB.iText2 && aB.iText2->Length())
            aP.TextFit(iView.U(78), y + iView.U(34), *aB.iText2, KUiSub, iView.U(13), w - iView.U(100));
        break;
        }
    case EBMoods:
        {
        TInt cw = (w - iView.U(16) * 2 - iView.U(10)) / 2;
        TInt x = iView.U(16);
        const CUiItem* its[2] = { aB.iItem, aB.iItem2 };
        for (TInt k = 0; k < 2; k++)
            {
            if (!its[k]) continue;
            aP.RRect(x, y + iView.U(4), x + cw, y + bh - iView.U(4), iView.U(8), KUiChip);
            aP.Rect(x, y + iView.U(12), x + iView.U(4), y + bh - iView.U(12), its[k]->iColor ? its[k]->iColor : KUiAcc);
            aP.TextFit(x + iView.U(16), y + iView.U(17), *its[k]->iTitle, KUiFg, iView.U(14), cw - iView.U(24), ETrue);
            x += cw + iView.U(10);
            }
        break;
        }
    case EBHeader:
        {
        if (!iItem) break;
        TInt a = iView.U(150);
        if (iItem->iKind == EKindArtist)
            {
            // a channel: its round picture
            TInt d = iView.U(128);
            iView.Avatar(aP, iItem->iAvatar ? iItem->iAvatar : iItem->iThumb, *iItem->iTitle,
                         (w - d) / 2, y + iView.U(8) + (a - d) / 2, d);
            }
        else
            {
            // a playlist or video: its 16:9 picture with rounded corners
            TInt aw = a * 16 / 9;
            iView.ArtWide(aP, iItem, (w - aw) / 2, y + iView.U(8), aw, iView.U(12), KUiBg);
            }
        TInt ty = y + a + iView.U(16);
        aP.TextFit(iView.U(16), ty, *iItem->iTitle, KUiFg, iView.U(20), w - iView.U(130), ETrue);
        const TDesC& sub = iItem->iSub->Length() ? *iItem->iSub : *iItem->iArtist;
        aP.TextFit(iView.U(16), ty + iView.U(26), sub, KUiSub, iView.U(12), w - iView.U(130));
        if (Tracks())
            {
            DrawRoundBtn(aP, w - iView.U(42), ty + iView.U(22), iView.U(48), EIcPlay, ETrue);
            DrawRoundBtn(aP, w - iView.U(98), ty + iView.U(22), iView.U(40), EIcShuffle, EFalse);
            }
        break;
        }
    case EBListHead:
        {
        if (aB.iArg) { DrawCardHead(aP, aB); break; }
        if (aB.iText) aP.TextFit(iView.U(16), y + iView.U(6), *aB.iText, KUiFg, iView.U(22), w - iView.U(140), ETrue);
        if (aB.iText2) aP.TextFit(iView.U(16), y + iView.U(38), *aB.iText2, KUiSub, iView.U(13), w - iView.U(140));
        if (iType == EPageList && Tracks())
            {
            DrawRoundBtn(aP, w - iView.U(46), y + iView.U(30), iView.U(48), EIcPlay, ETrue);
            DrawRoundBtn(aP, w - iView.U(102), y + iView.U(30), iView.U(40), EIcShuffle, EFalse);
            }
        break;
        }
    default:
        break;     // rows / chips: strips drawn on top every frame
        }
    }

void CUiPage::PaintStrip(TUiPainter& aP, TInt aId, TInt aW, TInt aH)
    {
    if (aId < 0 || aId >= iBlocks.Count()) return;
    const TUiBlock& b = iBlocks[aId];
    if (b.iKind == EBChips)
        {
        TInt n = ChipCount(), sel = ChipOn();
        for (TInt i = 0; i < n && i + 1 < iChipX.Count(); i++)
            {
            TInt x1 = i == 0 ? iChipX[0] : iChipX[i] + iView.U(8);
            TInt x2 = iChipX[i + 1];
            TBool on = i == sel;
            if (iSortChips)
                {
                aP.RRect(x1, iView.U(7), x2, aH - iView.U(7), iView.U(16), on ? KUiGreen : 0x202020);
                aP.TextCentre((x1 + x2) / 2, (aH - iView.U(13)) / 2 - iView.U(1), ChipName(i), on ? 0x0A0A0A : 0xE6E6E6, iView.U(13), on);
                continue;
                }
            aP.RRect(x1, iView.U(8), x2, aH - iView.U(8), iView.U(8), on ? KUiFg : KUiChip);
            aP.Text(x1 + iView.U(12), (aH - iView.U(13)) / 2 - iView.U(1), ChipName(i), on ? 0x000000 : KUiFg, iView.U(13));
            }
        return;
        }
    if (b.iKind != EBRow || !b.iList) return;
    HB_STAGE("strip paint");
    const RPointerArray<CUiItem>& items = *b.iList;
    TInt card = iView.U(KRowCard), gap = iView.U(12), x0 = iView.U(12);
    TInt ph = card * 9 / 16;
    TInt n = Min(items.Count(), KMaxRowItems);
    // thumbnails only for the cards on screen and about a screen to the right
    CUiStrip* st = b.iStrip;
    TInt sx = st ? st->iScroll.Pos() : 0;
    TInt fx0 = sx - iView.W() / 2, fx1 = sx + iView.W() * 2;
    if (st) { st->iFetchX0 = fx0; st->iFetchX1 = fx1; }
    TBool missed = EFalse;
    for (TInt i = 0; i < n; i++)
        {
        const CUiItem& it = *items[i];
        TInt x = x0 + i * (card + gap);
        if (x >= aW) break;
        iView.BeginThumbScope(x + card > fx0 && x < fx1);
        const TDesC& sub = it.iSub->Length() ? *it.iSub : (it.iArtist->Length() ? *it.iArtist : KindName(it.iKind));
        if (it.iKind == EKindArtist)
            {
            // a channel: round picture, name and details centred under it
            TInt d = ph;
            iView.Avatar(aP, it.iAvatar ? it.iAvatar : it.iThumb, *it.iTitle, x + (card - d) / 2, iView.U(4), d);
            if (iView.ThumbMissed()) missed = ETrue;
            iView.SetThumbFetch(ETrue);
            TBuf<64> t;
            aP.Fit(*it.iTitle, iView.U(14), card, EFalse, t);
            aP.TextCentre(x + card / 2, iView.U(4) + ph + iView.U(10), t, KUiFg, iView.U(14));
            aP.Fit(sub, iView.U(12), card, EFalse, t);
            aP.TextCentre(x + card / 2, iView.U(4) + ph + iView.U(30), t, KUiSub, iView.U(12));
            continue;
            }
        iView.ArtWide(aP, &it, x, iView.U(4), card, iView.U(8), KUiBg);
        if (iView.ThumbMissed()) missed = ETrue;
        iView.SetThumbFetch(ETrue);
        Badge(aP, it, x + card - iView.U(4), iView.U(4) + ph - iView.U(4));
        TInt lines = aP.Wrap(*it.iTitle, x, iView.U(4) + ph + iView.U(8), card - iView.U(20), iView.U(14), KUiFg,
                             2, EFalse, iView.U(19), ETrue);
        if (lines < 1) lines = 1;
        aP.TextFit(x, iView.U(4) + ph + iView.U(12) + lines * iView.U(19), sub, KUiSub, iView.U(12), card - iView.U(20));
        aP.Icon(EIcMore, x + card - iView.U(6), iView.U(4) + ph + iView.U(16), iView.U(14), KUiFg);
        }
    if (st) st->iMissing = missed;
    }

void CUiPage::Draw(TUiPainter& aP, const TRect& aArea)
    {
    if (!iBuilt) Rebuild();
    iArea = aArea;
    UpdateMax();
    CFbsBitGc& gc = aP.Gc();
    gc.SetClippingRect(aArea);
    TInt scroll = iScroll.Pos();
    iTiles->Blit(gc, scroll, aArea);
    TInt vh = aArea.Height();
    for (TInt i = 0; i < iBlocks.Count(); i++)
        {
        const TUiBlock& b = iBlocks[i];
        if (!b.iStrip) continue;
        if (b.iY + b.iH <= scroll || b.iY >= scroll + vh) continue;
        CUiStrip* st = b.iStrip;
        if (st->iMissing && !st->iDirty && !st->iScroll.Moving() && st != iDragStrip &&
            (st->iScroll.Pos() < st->iFetchX0 + iView.W() / 2 || st->iScroll.Pos() + iView.W() > st->iFetchX1 - iView.W() / 2))
            st->iDirty = ETrue;      // scrolled sideways to cards painted without thumbnails
        b.iStrip->Prepare(iView.Mode(), iView.Fonts(), *this, iView.W(), KUiBg);
        b.iStrip->Blit(gc, aArea.iTl.iX, aArea.iTl.iY + b.iY - scroll, iView.W());
        }
    if (iSelect) DrawSelBar(aP);
    if (iDown && iDrag == 0 && !iStopped && iPress.iType != EActNone)
        iView.Veil(gc, iPress.iBox);
    // scroll bar
    TInt mx = iScroll.Max();
    if (mx > 0 && iTotal > 0)
        {
        TInt bar = Max(iView.U(30), vh * vh / (iTotal + 1));
        TInt by = aArea.iTl.iY + (TInt)((TInt64)(vh - bar) * scroll / mx);
        TBool fast = iTotal > 3 * vh;       // long list: the bar can be dragged
        aP.Rect(aArea.iBr.iX - iView.U(fast ? 6 : 3), by, aArea.iBr.iX, by + bar, iBarDrag ? KUiFg : KUiCard2);
        if (iBarDrag)
            {
            // first letter of the row at the top of the view
            TInt i = BlockAt(scroll + iView.U(4));
            for (; i >= 0 && i < iBlocks.Count() && iBlocks[i].iKind != EBItem; i++) {}
            if (i >= 0 && i < iBlocks.Count())
                {
                TBuf<1> l;
                const TDesC& t = *iBlocks[i].iItem->iTitle;
                if (t.Length()) { l.Append(t[0]); l.UpperCase(); }
                TInt s2 = iView.U(64);
                TInt bx = aArea.iBr.iX - iView.U(24) - s2, bcy = Min(Max(by + bar / 2, aArea.iTl.iY + s2 / 2), aArea.iBr.iY - s2 / 2);
                aP.RRect(bx, bcy - s2 / 2, bx + s2, bcy + s2 / 2, iView.U(12), KUiChip);
                aP.TextCentre(bx + s2 / 2, bcy - iView.U(16), l, KUiFg, iView.U(32), ETrue);
                }
            }
        }
    gc.CancelClippingRect();
    }

// ------------------------------------------------------------------ input
TInt CUiPage::BlockAt(TInt aY) const
    {
    TInt lo = 0, hi = iBlocks.Count() - 1;
    while (lo <= hi)
        {
        TInt mid = (lo + hi) / 2;
        const TUiBlock& b = iBlocks[mid];
        if (aY < b.iY) hi = mid - 1;
        else if (aY >= b.iY + b.iH) lo = mid + 1;
        else return mid;
        }
    return -1;
    }

TBool CUiPage::HitTest(const TPoint& aPt, TUiAction& aAct)
    {
    aAct = TUiAction();
    if (!iArea.Contains(aPt)) return EFalse;
    if (iSelect)
        {
        TRect bar = SelBar();
        if (bar.Contains(aPt))
            {
            TInt q2, p2, d1;
            SelZones(q2, p2, d1);
            aAct.iType = EActBulk;
            if (aPt.iX < q2) { aAct.iArg = EBulkQueue; aAct.iBox = TRect(bar.iTl.iX, bar.iTl.iY, q2, bar.iBr.iY); }
            else if (aPt.iX < p2) { aAct.iArg = EBulkPlaylist; aAct.iBox = TRect(q2, bar.iTl.iY, p2, bar.iBr.iY); }
            else { aAct.iArg = EBulkDownload; aAct.iBox = TRect(d1, bar.iTl.iY, bar.iBr.iX, bar.iBr.iY); }
            return ETrue;
            }
        }
    TInt cy = aPt.iY - iArea.iTl.iY + iScroll.Pos();
    TInt i = BlockAt(cy);
    if (i < 0) return EFalse;
    const TUiBlock& b = iBlocks[i];
    TInt w = iView.W();
    TInt top = iArea.iTl.iY + b.iY - iScroll.Pos();     // screen y of the block
    TInt x = aPt.iX;
    aAct.iBox = TRect(0, top, w, top + b.iH);
    switch (b.iKind)
        {
    case EBTitle:
        if (b.iShelf && x >= w - iView.U(100))
            { aAct.iType = EActShelfMore; aAct.iShelf = b.iShelf; aAct.iBox.iTl.iX = w - iView.U(100); return ETrue; }
        return EFalse;
    case EBError:
        aAct.iType = EActRetry;
        return ETrue;
    case EBItem:
        if (iSelect && b.iAct == 1)
            {
            aAct.iType = EActSelRow; aAct.iArg = b.iArg;
            return ETrue;
            }
        {
        // the menu dots: right edge (cards: only beside the text, under the picture)
        TInt th = b.iIcon == EStyleCard ? w * 9 / 16 : 0;
        TBool menu = b.iIcon != EStyleChannel && x >= w - iView.U(44) && aPt.iY >= top + th;
        if (menu)
            { aAct.iType = EActItemMenu; aAct.iBox.iTl.iX = w - iView.U(44); aAct.iBox.iTl.iY = top + th; }
        else
            { aAct.iType = EActOpen; if (b.iIcon != EStyleCard) aAct.iBox.iBr.iX = w - iView.U(44); }
        aAct.iItem = b.iItem; aAct.iList = b.iList; aAct.iArg = b.iIndex;
        return ETrue;
        }
    case EBRow:
        {
        TInt sx = x + b.iStrip->iScroll.Pos();
        TInt card = iView.U(KRowCard), gap = iView.U(12), x0 = iView.U(12);
        if (sx < x0) return EFalse;
        TInt k = (sx - x0) / (card + gap);
        TInt inCard = (sx - x0) % (card + gap);
        if (inCard >= card || k >= Min(b.iList->Count(), KMaxRowItems)) return EFalse;
        aAct.iType = EActOpen;
        aAct.iItem = (*b.iList)[k]; aAct.iList = b.iList; aAct.iArg = k;
        TInt cx = x0 + k * (card + gap) - b.iStrip->iScroll.Pos();
        aAct.iBox = TRect(cx, top, cx + card, top + b.iH);
        return ETrue;
        }
    case EBChips:
        {
        TInt sx = x + b.iStrip->iScroll.Pos();
        TInt n = ChipCount();
        for (TInt k = 0; k < n && k + 1 < iChipX.Count(); k++)
            {
            TInt x1 = k == 0 ? iChipX[0] : iChipX[k] + iView.U(8);
            if (sx >= x1 && sx < iChipX[k + 1])
                {
                aAct.iType = iSortChips ? EActSort : (iHomeChips ? EActChip : EActFilter); aAct.iArg = k;
                TInt ox = b.iStrip->iScroll.Pos();
                aAct.iBox = TRect(x1 - ox, top + iView.U(8), iChipX[k + 1] - ox, top + b.iH - iView.U(8));
                return ETrue;
                }
            }
        return EFalse;
        }
    case EBLib:
        aAct.iType = b.iAct; aAct.iArg = b.iArg;
        return ETrue;
    case EBRecent:
        aAct.iType = EActRecent; aAct.iArg = b.iArg;
        return ETrue;
    case EBMore:
        aAct.iType = EActMore;
        aAct.iBox = TRect(iView.U(60), top + iView.U(10), w - iView.U(60), top + iView.U(54));
        return ETrue;
    case EBMoods:
        {
        TInt cw = (w - iView.U(16) * 2 - iView.U(10)) / 2;
        TBool right = x >= iView.U(16) + cw + iView.U(5);
        const CUiItem* it = right ? b.iItem2 : b.iItem;
        if (!it) return EFalse;
        aAct.iType = EActOpen; aAct.iItem = it;
        TInt bx = iView.U(16) + (right ? cw + iView.U(10) : 0);
        aAct.iBox = TRect(bx, top + iView.U(4), bx + cw, top + b.iH - iView.U(4));
        return ETrue;
        }
    case EBActions:
        for (TInt k = 0; k < 2; k++)
            {
            TInt x1, x2;
            ActPill(k, x1, x2);
            if (x >= x1 - iView.U(4) && x < x2 + iView.U(4))
                {
                aAct.iType = k == 0 ? EActSelect : EActBulk;
                aAct.iArg = k == 0 ? 0 : KBulkAll;
                aAct.iBox = TRect(x1, top + iView.U(6), x2, top + iView.U(38));
                return ETrue;
                }
            }
        return EFalse;
    case EBListHead:
        if (b.iArg)
            {
            // the card header: play at (w - 48, 80), shuffle at (w - 100, 80)
            if (!Tracks()) return EFalse;
            TInt cy0 = top + iView.U(80);
            if (aPt.iY < cy0 - iView.U(26) || aPt.iY >= cy0 + iView.U(26)) return EFalse;
            TInt px = w - iView.U(48), sx = w - iView.U(100);
            if (x >= px - iView.U(26))
                { aAct.iType = EActPlayAll; aAct.iArg = 0; aAct.iBox = TRect(px - iView.U(26), cy0 - iView.U(26), px + iView.U(26), cy0 + iView.U(26)); return ETrue; }
            if (x >= sx - iView.U(24) && x < sx + iView.U(24))
                { aAct.iType = EActPlayAll; aAct.iArg = 1; aAct.iBox = TRect(sx - iView.U(24), cy0 - iView.U(24), sx + iView.U(24), cy0 + iView.U(24)); return ETrue; }
            return EFalse;
            }
        // fall through: the plain header
    case EBHeader:
        {
        TInt cy0 = b.iKind == EBHeader ? top + iView.U(188) : top + iView.U(30);
        TInt px = b.iKind == EBHeader ? w - iView.U(42) : w - iView.U(46);
        TInt sx = b.iKind == EBHeader ? w - iView.U(98) : w - iView.U(102);
        if (!Tracks()) return EFalse;
        if (aPt.iY >= cy0 - iView.U(28) && aPt.iY < cy0 + iView.U(28))
            {
            if (x >= px - iView.U(28))
                { aAct.iType = EActPlayAll; aAct.iArg = 0; aAct.iBox = TRect(px - iView.U(28), cy0 - iView.U(28), px + iView.U(28), cy0 + iView.U(28)); return ETrue; }
            if (x >= sx - iView.U(24) && x < sx + iView.U(24))
                { aAct.iType = EActPlayAll; aAct.iArg = 1; aAct.iBox = TRect(sx - iView.U(24), cy0 - iView.U(24), sx + iView.U(24), cy0 + iView.U(24)); return ETrue; }
            }
        return EFalse;
        }
    default:
        return EFalse;
        }
    }

TBool CUiPage::BarHit(const TPoint& aPt) const
    {
    TInt vh = iArea.Height();
    TInt mx = iScroll.Max();
    if (mx <= 0 || iTotal <= 3 * vh || aPt.iX < iArea.iBr.iX - iView.U(26)) return EFalse;
    TInt bar = Max(iView.U(30), vh * vh / (iTotal + 1));
    TInt by = iArea.iTl.iY + (TInt)((TInt64)(vh - bar) * iScroll.Pos() / mx);
    return aPt.iY >= by - iView.U(36) && aPt.iY < by + bar + iView.U(36);
    }

void CUiPage::BarTo(TInt aY)
    {
    TInt vh = iArea.Height();
    TInt bar = Max(iView.U(30), vh * vh / (iTotal + 1));
    TInt range = vh - bar;
    if (range <= 0) return;
    TInt y = aY - iArea.iTl.iY - bar / 2;
    iScroll.SetPos((TInt)((TInt64)iScroll.Max() * Max(0, Min(range, y)) / range));
    }

void CUiPage::PointerDown(const TPoint& aPt, TInt64 aT)
    {
    if (BarHit(aPt))
        {
        iBarDrag = ETrue;
        iDown = ETrue;
        iScroll.Stop();
        iPress.iType = EActNone;
        BarTo(aPt.iY);
        iView.Redraw();
        return;
        }
    iDown = ETrue;
    iDownPt = aPt;
    iDownT = aT;
    iDrag = 0;
    iDragStrip = NULL;
    iStopped = iScroll.Down(aT, aPt.iY);
    if (iFlingStrip)
        {
        if (iFlingStrip->iScroll.Down(aT, aPt.iX)) iStopped = ETrue;
        iFlingStrip = NULL;
        }
    HitTest(aPt, iPress);
    iView.Redraw();
    }

void CUiPage::PointerDrag(const TPoint& aPt, TInt64 aT)
    {
    if (!iDown) return;
    if (iBarDrag) { BarTo(aPt.iY); iView.Redraw(); return; }
    if (iDrag == 0)
        {
        TInt tx = Abs(aPt.iX - iDownPt.iX);
        TInt ty = Abs(aPt.iY - iDownPt.iY);
        if (tx < iView.U(10) && ty < iView.U(10)) return;
        iDrag = 1;
        if (tx > ty)
            {
            TInt i = BlockAt(iDownPt.iY - iArea.iTl.iY + iScroll.Pos());
            if (i >= 0 && iBlocks[i].iStrip && iBlocks[i].iStrip->iScroll.Max() > 0)
                {
                iDrag = 2;
                iDragStrip = iBlocks[i].iStrip;
                iDragStrip->iScroll.Down(iDownT, iDownPt.iX);
                }
            }
        }
    if (iDrag == 1) iScroll.Drag(aT, aPt.iY);
    else if (iDragStrip) iDragStrip->iScroll.Drag(aT, aPt.iX);
    iView.Redraw();
    }

void CUiPage::PointerUp(const TPoint& aPt, TInt64 aT)
    {
    if (!iDown) return;
    iDown = EFalse;
    if (iBarDrag) { iBarDrag = EFalse; iView.Redraw(); return; }
    if (iDrag == 1)
        iScroll.Up(aT, aPt.iY);
    else if (iDrag == 2 && iDragStrip)
        {
        iDragStrip->iScroll.Up(aT, aPt.iX);
        if (iDragStrip->iScroll.Moving()) iFlingStrip = iDragStrip;
        }
    else if (!iStopped && iPress.iType != EActNone)
        {
        TUiAction a = iPress;
        // long press on a song = its menu (pys60)
        if (aT - iDownT > 600000 && a.iType == EActOpen && a.iItem && a.iItem->IsTrack())
            a.iType = EActItemMenu;
        iPress.iType = EActNone;
        iDrag = 0;
        iDragStrip = NULL;
        CUiView& view = iView;       // the action may pop (delete) this page: touch nothing of ours after it
        if (!HandleAction(a))
            view.DoAction(a);
        view.Redraw();
        return;
        }
    iDrag = 0;
    iDragStrip = NULL;
    iView.Redraw();
    }

TBool CUiPage::Animate(TInt64 aNow)
    {
    // long press on a song of a track list: select mode with that song chosen (no wait for the lift)
    if (iDown && iDrag == 0 && !iStopped && !iBarDrag && !iSelect && iSortable && iPress.iType == EActOpen &&
        iPress.iList == &iSorted && iPress.iArg >= 0 && iPress.iArg < iOrder.Count() && aNow - iDownT > 600000)
        {
        TInt src = iOrder[iPress.iArg];
        iPress.iType = EActNone;            // the lift does nothing now
        SetSelect(ETrue);
        ToggleRow(src);
        return ETrue;
        }
    TBool more = iScroll.Step(aNow);
    if (iFlingStrip)
        {
        if (iFlingStrip->iScroll.Step(aNow)) more = ETrue;
        else iFlingStrip = NULL;
        }
    return more;
    }

TBool CUiPage::Busy() const
    {
    return iDown || iScroll.Moving() || iFlingStrip != NULL;
    }

TBool CUiPage::Key(TInt aScan)
    {
    if (aScan == EStdKeyUpArrow || aScan == EStdKeyDownArrow)
        {
        TInt step = iView.U(120) * (aScan == EStdKeyDownArrow ? 1 : -1);
        iScroll.AnimateTo(iScroll.Pos() + step, UiNowUs());
        iView.Redraw();
        return ETrue;
        }
    return EFalse;
    }

TBool CUiPage::HandleAction(const TUiAction& aAct)
    {
    switch (aAct.iType)
        {
    case EActFilter:
        if (aAct.iArg != iFilter)
            {
            iFilter = aAct.iArg;
            if (iQuery && iQuery->Length())
                {
                iView.Model().Request(EFeedSearch, NULL, *iQuery, iFilter);
                iRequested = ETrue;
                }
            Rebuild();
            }
        return ETrue;
    case EActRecent:
        {
        const RPointerArray<HBufC>* s = NULL;
        iView.Model().Strings(aAct.iArg / 1000, s);
        TInt i = aAct.iArg % 1000;
        if (s && i < s->Count() && iType == EPageSearch)
            {
            TBuf<128> q;
            q.Copy((*s)[i]->Left(128));
            TRAPD(err, SetQueryL(q));
            if (err != KErrNone) UiLog(_L("recent search failed %d"), err);
            iView.ChromeChanged();
            }
        return ETrue;
        }
    case EActMore:
        if (iFeed >= 0) { iView.Model().More(iFeed); Rebuild(); }
        return ETrue;
    case EActSort:
        if (aAct.iArg != iSort && aAct.iArg >= 0 && aAct.iArg < ESortCount)
            {
            iSort = aAct.iArg;
            iView.Model().SetSetting(LikedPage() ? ESetSortLiked : ESetSortOther, iSort);
            Rebuild();
            // back to the first song (keep the view on the chips when they were scrolled past)
            TInt top = 0;
            for (TInt i = 0; i < iBlocks.Count(); i++)
                if (iBlocks[i].iKind == EBChips) { top = iBlocks[i].iY; break; }
            if (iScroll.Pos() > top) iScroll.SetPos(top);
            iView.Redraw();
            }
        return ETrue;
    case EActSelect:
        if (aAct.iArg == 1) SelectAll(!AllSelected());
        else SetSelect(!iSelect);
        return ETrue;
    case EActSelRow:
        ToggleRow(aAct.iArg);
        return ETrue;
    case EActBulk:
        BulkAction(aAct.iArg);            // may replace this list's items: the last thing done here
        return ETrue;
    case EActRetry:
        if (iFeed >= 0)
            {
            iView.Model().Request(iFeed, iItem, Query(), iFilter);
            iRequested = ETrue;
            Rebuild();
            }
        return ETrue;
    case EActPlayAll:
        {
        const RPointerArray<CUiItem>* t = Tracks();
        if (t && t->Count())
            {
            TRAPD(err, iView.Model().PlayItemsL(*t, 0, aAct.iArg != 0));
            if (err != KErrNone) UiLog(_L("play all failed %d"), err);
            }
        return ETrue;
        }
    default:
        return EFalse;
        }
    }

// ------------------------------------------------------------------ updates
void CUiPage::ModelChanged(TInt aWhat, TInt aFeed)
    {
    if ((aWhat & EChgFeed) && iFeed >= 0 && (aFeed == iFeed || aFeed < 0))
        {
        if (iBuilding) { iPending = ETrue; return; }
        // the model replaced the shelves: drop every pointer into them at once
        if (iActive) Rebuild();
        else ClearBlocks();
        return;
        }
    if ((aWhat & EChgPlayer) && iBuilt)
        {
        // the playing row is drawn in the accent colour
        iTiles->InvalidateAll();
        for (TInt i = 0; i < iStrips.Count(); i++) iStrips[i]->iDirty = ETrue;
        }
    if ((aWhat & EChgLibrary) && (iType == EPageSettings || iType == EPageLibrary) && iActive)
        Rebuild();
    else if ((aWhat & EChgLibrary) && iSortable && iBuilt)
        iTiles->InvalidateAll();          // download marks
    }

void CUiPage::ThumbReady(const TDesC8& aUrl)
    {
    if (!iBuilt) return;
    if (iItem && (*iItem->iThumb == aUrl || (iItem->iAvatar && *iItem->iAvatar == aUrl)))
        for (TInt i = 0; i < iBlocks.Count(); i++)
            if (iBlocks[i].iKind == EBHeader)
                iTiles->Invalidate(iBlocks[i].iY, iBlocks[i].iY + iBlocks[i].iH);
    for (TInt i = 0; i < iBlocks.Count(); i++)
        {
        const TUiBlock& b = iBlocks[i];
        if (b.iKind == EBItem && (*b.iItem->iThumb == aUrl || (b.iItem->iAvatar && *b.iItem->iAvatar == aUrl)))
            iTiles->Invalidate(b.iY, b.iY + b.iH);
        else if (b.iKind == EBRow && b.iStrip && !b.iStrip->iDirty)
            {
            TInt n = Min(b.iList->Count(), KMaxRowItems);
            for (TInt k = 0; k < n; k++)
                {
                const CUiItem* it = (*b.iList)[k];
                if (*it->iThumb == aUrl || (it->iAvatar && *it->iAvatar == aUrl)) { b.iStrip->iDirty = ETrue; break; }
                }
            }
        }
    }

TBool CUiPage::Idle()
    {
    if (!iBuilt) return EFalse;
    TInt vh = ViewH();
    if (iTiles->Prerender(iScroll.Pos(), vh, iTotal + iView.U(12))) return ETrue;
    // strips within a screen of the view
    TInt scroll = iScroll.Pos();
    for (TInt i = 0; i < iBlocks.Count(); i++)
        {
        const TUiBlock& b = iBlocks[i];
        if (!b.iStrip || !(b.iStrip->iDirty || !b.iStrip->iCanvas)) continue;
        if (b.iY + b.iH <= scroll - vh || b.iY >= scroll + 2 * vh) continue;
        b.iStrip->Prepare(iView.Mode(), iView.Fonts(), *this, iView.W(), KUiBg);
        return ETrue;
        }
    return EFalse;
    }

void CUiPage::Activated()
    {
    iActive = ETrue;
    if (iType == EPageDetail && iBuilt == EFalse)
        {
        // the detail feed is shared: ask again for this page's item
        iView.Model().Request(EFeedDetail, iItem, KNullDesC, 0);
        iRequested = ETrue;
        }
    if (!iBuilt) Rebuild();
    }

void CUiPage::Deactivated()
    {
    iActive = EFalse;
    iDown = EFalse;
    iBarDrag = EFalse;
    iScroll.Stop();
    iFlingStrip = NULL;
    // free the wide strip bitmaps of pages under the stack
    for (TInt i = 0; i < iStrips.Count(); i++) iStrips[i]->Free();
    }
