// ui_view: see ui_view.h
#include <coemain.h>
#include <eikenv.h>
#include <eikappui.h>
#include <eikon.hrh>
#include <e32keys.h>
#include <apgtask.h>
#include <aknquerydialog.h>
#include <retrotube.rsg>
#include "ui_view.h"
#include "ui_page.h"
#include "ui_player.h"
#include "ui_watch.h"
#include "ui_text.h"
#include "ui_log.h"
#include "app.hrh"

const TInt KFramePeriodUs = 16667;     // 60 Hz
_LIT(KSelAll, "Select all");
_LIT(KSelNone, "Select none");
const TInt KStatPeriodUs = 2000000;    // frame stats every 2 s while animating

// ------------------------------------------------------------------ life
CUiView* CUiView::NewL(MUiModel& aModel, MUiThumbSource* aThumbSource, RFs& aFs)
    {
    CUiView* self = new (ELeave) CUiView(aModel, aFs);
    CleanupStack::PushL(self);
    self->ConstructL(aThumbSource);
    CleanupStack::Pop(self);
    return self;
    }

CUiView::CUiView(MUiModel& aModel, RFs& aFs) : iModel(aModel), iFs(aFs)
    {
    iThumbFetch = ETrue;
    }

void CUiView::ConstructL(MUiThumbSource* aThumbSource)
    {
    CreateWindowL();
    CWsScreenDevice* sd = CCoeEnv::Static()->ScreenDevice();
    iSize = sd->SizeInPixels();
    iMode = sd->DisplayMode();
    if (iMode == EColor16MA || iMode == EColor16M) iMode = EColor16MU;
    if (iMode != EColor16MU && iMode != EColor64K) iMode = EColor16MU;
    UiLog(_L("view: screen %dx%d, display mode %d, buffers mode %d"), iSize.iWidth, iSize.iHeight,
          sd->DisplayMode(), iMode);
    EnableDragEvents();
    Window().SetPointerGrab(ETrue);
    UiLog(_L("boot: view buffers"));
    iFontCanvas = CUiCanvas::NewL(TSize(4, 4), iMode);
    iFonts = CUiFonts::NewL(iFontCanvas->Device());
    CreateBuffersL();
    UiLog(_L("boot: view thumbs"));
    iThumbs = CUiThumbs::NewL(iFs, *this, iMode);
    iThumbs->SetSource(aThumbSource);
    iTimer = CUiFrameTimer::NewL(*this, KFramePeriodUs);
    iIdle = CIdle::NewL(CActive::EPriorityIdle);
    iToastTimer = CPeriodic::NewL(CActive::EPriorityStandard);
    UiLog(_L("boot: view pages"));
    iRoots[ETabHome] = CUiPage::NewL(*this, EPageHome);
    iRoots[ETabExplore] = CUiPage::NewL(*this, EPageExplore);
    iRoots[ETabLibrary] = CUiPage::NewL(*this, EPageLibrary);
    iPlayer = CUiPlayer::NewL(*this);
    iWatch = CUiWatch::NewL(*this);
    UiLog(_L("boot: view hook model"));
    iModel.SetObserver(this);
    iModel.SetHost(this);
    SetExtentToWholeScreen();
    ActivateL();
    iTopDirty = iBottomDirty = ETrue;
    UiLog(_L("boot: view home page activated"));
    iRoots[ETabHome]->Activated();
    Redraw();
    UiLog(_L("boot: view ready"));
    }

void CUiView::CreateBuffersL()
    {
    delete iBack; iBack = NULL;
    delete iTop; iTop = NULL;
    delete iBottom; iBottom = NULL;
    delete iVeilWhite; iVeilWhite = NULL;
    delete iVeilMask; iVeilMask = NULL;
    iBack = CUiCanvas::NewL(iSize, iMode, ETrue);
    iTop = CUiCanvas::NewL(TSize(iSize.iWidth, U(56)), iMode);
    iBottom = CUiCanvas::NewL(TSize(iSize.iWidth, U(52) + U(56)), iMode);
    TSize vs(iSize.iWidth, U(240));
    iVeilWhite = CUiCanvas::NewL(vs, iMode);
    iVeilWhite->Gc().SetBrushColor(KRgbWhite);
    iVeilWhite->Gc().Clear();
    iVeilMask = CUiCanvas::NewL(vs, EGray256);
    iVeilMask->Gc().SetBrushColor(TRgb::Gray256(0x40));
    iVeilMask->Gc().Clear();
    iTopDirty = iBottomDirty = ETrue;
    }

CUiView::~CUiView()
    {
    iModel.SetObserver(NULL);
    iModel.SetHost(NULL);
    delete iTimer;
    delete iIdle;
    delete iToastTimer;
    delete iPlayer;
    delete iWatch;
    iStack.ResetAndDestroy();
    for (TInt i = 0; i < ETabCount; i++) delete iRoots[i];
    delete iThumbs;
    delete iBack;
    delete iTop;
    delete iBottom;
    delete iVeilWhite;
    delete iVeilMask;
    for (TInt i = 0; i < KMasks; i++) delete iCircleMask[i];
    delete iFonts;          // releases fonts on the font canvas device
    delete iFontCanvas;
    delete iToast;
    }

// ------------------------------------------------------------------ screens
CUiPage* CUiView::TopPage()
    {
    if (iStack.Count()) return iStack[iStack.Count() - 1];
    return iRoots[iTab];
    }

CUiScreen* CUiView::Active()
    {
    if (iPlayerOpen) return iPlayer;
    return TopPage();
    }

TBool CUiView::HasMini()
    {
    return iModel.Current() != NULL;
    }

TRect CUiView::ContentRect() const
    {
    TInt tabs = iSize.iHeight - U(56);
    TInt bottom = const_cast<CUiView*>(this)->HasMini() ? tabs - U(52) : tabs;
    return TRect(0, U(56), iSize.iWidth, bottom);
    }

void CUiView::PushL(CUiPage* aPage)
    {
    CleanupStack::PushL(aPage);
    iStack.AppendL(aPage);
    CleanupStack::Pop(aPage);
    if (iPlayerOpen) { iPlayer->Deactivated(); iPlayerOpen = EFalse; }
    CUiPage* under = iStack.Count() > 1 ? iStack[iStack.Count() - 2] : iRoots[iTab];
    under->Deactivated();
    aPage->Activated();
    ChromeChanged();
    }

void CUiView::Back()
    {
    if (iPlayerOpen)
        {
        if (iPlayer->Tab() != ENowPlayer) iPlayer->SetTab(ENowPlayer);
        else OpenPlayer(EFalse);
        return;
        }
    if (TopPage()->LeaveSelect()) return;      // Back first leaves select mode
    if (iStack.Count())
        {
        CUiPage* p = iStack[iStack.Count() - 1];
        p->Deactivated();
        iStack.Remove(iStack.Count() - 1);
        delete p;
        TopPage()->Activated();
        ChromeChanged();
        return;
        }
    if (iTab != ETabHome) { SetTab(ETabHome); return; }
    // at the root: to the background, keep playing (pys60 behaviour)
    TApaTask task(CEikonEnv::Static()->WsSession());
    task.SetWgId(CEikonEnv::Static()->RootWin().Identifier());
    task.SendToBackground();
    }

void CUiView::SetTab(TInt aTab)
    {
    if (iPlayerOpen) OpenPlayer(EFalse);
    TopPage()->Deactivated();
    iStack.ResetAndDestroy();
    iTab = aTab;
    iRoots[iTab]->Activated();
    ChromeChanged();
    }

void CUiView::OpenPlayer(TBool aOpen)
    {
    if (aOpen == iPlayerOpen) return;
    if (aOpen)
        {
        TopPage()->Deactivated();
        iPlayerOpen = ETrue;
        iPlayer->Activated();
        }
    else
        {
        iPlayer->Deactivated();
        iPlayerOpen = EFalse;
        TopPage()->Activated();
        }
    ChromeChanged();
    }

void CUiView::Exit()
    {
    TRAP_IGNORE(CEikonEnv::Static()->EikAppUi()->HandleCommandL(EEikCmdExit));
    }

void CUiView::ShowBenchL()
    {
    _LIT(KTitle, "Scroll test");
    TBuf<16> t(KTitle);
    CUiPage* p = CUiPage::NewL(*this, EPageList, NULL, &t);
    CleanupStack::PushL(p);
    static const char* const KArtists[] =
        { "Arijit Singh", "A. R. Rahman", "Shreya Ghoshal", "Anirudh Ravichander", "Sid Sriram",
          "Daft Punk", "Nils Frahm", "Radiohead", "Ilaiyaraaja", "Bombay Jayashri" };
    static const TUint32 KCols[] =
        { 0xE0574A, 0xF0A030, 0xE8D04A, 0x6CC04A, 0x3FB8A8, 0x4A90E0, 0x7A5CE0, 0xC050C0, 0xE05A8A, 0x8A8A8A };
    for (TInt i = 0; i < 60; i++)
        {
        TBuf8<64> title;
        title.Format(_L8("Song title number %d"), i + 1);
        title.Append('\0');
        TBuf8<16> id;
        id.Format(_L8("bench%d"), i);
        id.Append('\0');
        CUiItem* it = CUiItem::NewL(EKindSong, (const char*)id.Ptr(), (const char*)title.Ptr(),
                                    KArtists[i % 10], "Fake album", NULL, NULL, 150 + (i * 37) % 200);
        it->iColor = KCols[(i * 3) % 10];
        CleanupStack::PushL(it);
        p->AdoptItemL(it);
        CleanupStack::Pop(it);
        }
    p->SetSubL(_L("60 rows: fling it. Stats in E:\\retrotube_log.txt"));
    CleanupStack::Pop(p);
    PushL(p);
    }

// ------------------------------------------------------------------ actions
void CUiView::DoAction(const TUiAction& a)
    {
    HB_STAGE("action");
    // the model does menus, library / settings rows and chips itself
    if (a.iType != EActBack && a.iType != EActTab && iModel.UiAction(a.iType, a.iArg, a.iItem))
        {
        ChromeChanged();
        return;
        }
    switch (a.iType)
        {
    case EActBack: Back(); break;
    case EActTab: SetTab(a.iArg); break;
    case EActSearch:
        {
        CUiPage* p = NULL;
        TRAPD(err, p = CUiPage::NewL(*this, EPageSearch); PushL(p));
        if (err == KErrNone) { TRAP(err, QueryL()); }
        break;
        }
    case EActQuery: { TRAP_IGNORE(QueryL()); break; }
    case EActAppMenu:
        {
        TRAP_IGNORE(PushL(CUiPage::NewL(*this, EPageSettings)));
        break;
        }
    case EActOpen:
        {
        if (!a.iItem || a.iItem->iKind == EKindText) break;
        if (a.iItem->IsTrack())
            {
            TInt err = KErrNone;
            if (a.iList) { TRAP(err, iModel.PlayItemsL(*a.iList, a.iArg, EFalse)); }
            else
                {
                RPointerArray<CUiItem> one;
                err = one.Append(const_cast<CUiItem*>(a.iItem));
                if (err == KErrNone) { TRAP(err, iModel.PlayItemsL(one, 0, EFalse)); }
                one.Close();
                }
            if (err != KErrNone) UiLog(_L("play failed %d"), err);
            }
        else
            {
            TRAPD(err, PushL(CUiPage::NewL(*this, EPageDetail, a.iItem)));
            if (err != KErrNone) UiLog(_L("open failed %d"), err);
            }
        break;
        }
    case EActItemMenu:
        iModel.Command(ECmdItemMenu, a.iItem, 0);
        break;
    case EActToggle: iModel.Command(ECmdToggle, NULL, 0); break;
    case EActNext: iModel.Command(ECmdNext, NULL, 0); break;
    case EActPrev: iModel.Command(ECmdPrev, NULL, 0); break;
    case EActNowOpen: OpenPlayer(ETrue); break;
    case EActNowClose: OpenPlayer(EFalse); break;
    case EActNowTab: iPlayer->SetTab(a.iArg); break;
    case EActLike: iModel.Command(ECmdLike, a.iItem, 0); break;
    case EActDislike: iModel.Command(ECmdDislike, a.iItem, 0); break;
    case EActShuffle: iModel.Command(ECmdShuffle, NULL, 0); break;
    case EActRepeat: iModel.Command(ECmdRepeat, NULL, 0); break;
    case EActVol: iModel.Command(ECmdVolume, NULL, a.iArg); break;
    case EActJump: iModel.Command(ECmdJump, NULL, a.iArg); break;
    case EActQMenu: iModel.Command(ECmdQueueMenu, NULL, a.iArg); break;
    case EActPlayerMenu: iModel.Command(ECmdPlayerMenu, iModel.Current(), 0); break;
    case EActLib:
        if (a.iArg == ELibSettings) { TRAP_IGNORE(PushL(CUiPage::NewL(*this, EPageSettings))); }
        else if (a.iArg == ELibBench) { TRAP_IGNORE(ShowBenchL()); }
        else Toast(_L("Not wired yet (fake data)"));
        break;
    case EActSetting:
        if (a.iArg == KSetExit) Exit();
        else if (a.iArg == KSetBench) { TRAP_IGNORE(ShowBenchL()); }
        else
            {
            TInt v = iModel.Setting(a.iArg) ? 0 : 1;
            iModel.SetSetting(a.iArg, v);
            if (a.iArg == ESetRomanize)
                {
                UiSetRomanize(v);
                Toast(_L("Applies to newly loaded titles"));
                }
            TopPage()->Rebuild();
            }
        break;
    case EActSelect:
    case EActBulk:
        if (!iPlayerOpen) TopPage()->HandleAction(a);   // the select mode top bar
        break;
    case EActShelfMore:
        {
        if (!a.iShelf) break;
        CUiPage* p = NULL;
        TRAPD(err,
            p = CUiPage::NewL(*this, EPageList, NULL, a.iShelf->iTitle);
            CleanupStack::PushL(p);
            for (TInt i = 0; i < a.iShelf->iItems.Count(); i++)
                {
                CUiItem* c = a.iShelf->iItems[i]->CloneL();
                CleanupStack::PushL(c);
                p->AdoptItemL(c);
                CleanupStack::Pop(c);
                }
            CleanupStack::Pop(p);
            PushL(p));
        if (err != KErrNone) UiLog(_L("shelf open failed %d"), err);
        break;
        }
    default:
        break;
        }
    Redraw();
    }

// ------------------------------------------------------------------ MUiHost
void CUiView::HostToast(const TDesC& aText) { Toast(aText); }

static void DestroyItems(TAny* aItems)
    {
    static_cast<RPointerArray<CUiItem>*>(aItems)->ResetAndDestroy();
    }

void CUiView::HostListL(const TDesC& aTitle, const TDesC& aEmpty, RPointerArray<CUiItem>& aItems,
                        TInt aKey, TBool aReplace)
    {
    CleanupStack::PushL(TCleanupItem(DestroyItems, &aItems));
    CUiPage* top = TopPage();
    if (aReplace)
        {
        if (top->Type() == EPageList && top->Key() == aKey && aKey != 0)
            {
            top->ResetItems();
            while (aItems.Count())
                {
                top->AdoptItemL(aItems[0]);
                aItems.Remove(0);
                }
            top->Rebuild();
            }
        CleanupStack::PopAndDestroy();     // whatever was not adopted
        Redraw();
        return;
        }
    CUiPage* p = CUiPage::NewL(*this, EPageList, NULL, &aTitle);
    CleanupStack::PushL(p);
    p->SetKey(aKey);
    if (aEmpty.Length()) p->SetEmptyL(aEmpty);
    while (aItems.Count())
        {
        p->AdoptItemL(aItems[0]);
        aItems.Remove(0);
        }
    CleanupStack::Pop(p);
    CleanupStack::PopAndDestroy();         // items (empty now)
    PushL(p);
    Redraw();
    }

void CUiView::HostOpenL(TInt aPageType, const CUiItem* aItem)
    {
    if (aPageType == EPageSearch)
        {
        TUiAction a;
        a.iType = EActSearch;
        DoAction(a);
        return;
        }
    CUiPage* p = CUiPage::NewL(*this, aPageType, aItem);
    if (aPageType == EPageSettings)
        {
        CleanupStack::PushL(p);
        TBuf<32> v;
        v.Copy(_L8("RetroTube " RT_VERSION));
        p->SetSubL(v);
        CleanupStack::Pop(p);
        }
    PushL(p);
    Redraw();
    }

void CUiView::HostWatch(const CUiWatchInfo* aInfo)
    {
    iWatch->SetInfo(aInfo);
    }

MVideoPanel* CUiView::HostVideoPanel()
    {
    return iWatch;
    }

void CUiView::HostRefresh()
    {
    if (!iPlayerOpen) TopPage()->Rebuild();
    ChromeChanged();
    }

void CUiView::HostBack() { Back(); Redraw(); }
void CUiView::HostExit() { Exit(); }
TInt CUiView::HostPageType() { return TopPage()->Type(); }
TInt CUiView::HostPageKey() { return TopPage()->Key(); }

void CUiView::QueryL()
    {
    CUiPage* page = TopPage();
    if (iPlayerOpen || page->Type() != EPageSearch) return;
    TBuf<128> q;
    q.Copy(page->Query().Left(128));
    CAknTextQueryDialog* dlg = CAknTextQueryDialog::NewL(q);
    if (dlg->ExecuteLD(R_RYTMN_QUERY))
        {
        q.Trim();
        page->SetQueryL(q);
        }
    ChromeChanged();
    DrawNow();
    }

void CUiView::Toast(const TDesC& aText)
    {
    delete iToast;
    iToast = aText.Alloc();
    iToastUntil = UiNowUs() + 2500000;
    iToastTimer->Cancel();
    iToastTimer->Start(2600000, 2600000, TCallBack(ToastCb, this));
    Redraw();
    }

TInt CUiView::ToastCb(TAny* aSelf)
    {
    CUiView* v = static_cast<CUiView*>(aSelf);
    v->iToastTimer->Cancel();
    v->Redraw();
    return 0;
    }

// ------------------------------------------------------------------ drawing helpers
void CUiView::ArtUrl(TUiPainter& aP, const TDesC8& aUrl, TUint32 aColor, TInt x, TInt y, TInt s)
    {
    CFbsBitmap* b = NULL;
    if (aUrl.Length() == 5 && aUrl.Left(4) == _L8("ico:"))
        {
        // a coloured tile with a glyph (local music sections)
        static const TInt KGlyph[] = { EIcVideo, EIcPerson, EIcLibrary, EIcQueue, EIcShuffle, EIcDl, EIcPlus };
        TInt gi = aUrl[4] - '0';
        if (gi < 0 || gi > 6) gi = 0;
        TUint32 tc2 = aColor ? aColor : KUiCard2;
        aP.RRect(x, y, x + s, y + s, U(12), tc2);
        aP.Icon(KGlyph[gi], x + s / 2, y + s / 2, s * 11 / 20, 0xFFFFFF);
        return;
        }
    if (aUrl.Length())
        {
        b = iThumbs->Get(aUrl, s, iThumbFetch);
        if (!b && !iThumbFetch && !iThumbs->Failed(aUrl)) iThumbMissed = ETrue;
        }
    if (b) { aP.Image(b, x, y); return; }
    TUint32 c = aColor ? aColor : KUiCard2;
    aP.RRect(x, y, x + s, y + s, U(4), c);
    aP.Icon(EIcVideo, x + s / 2, y + s / 2, s / 2, aColor ? UiBlend(aColor, 0xFFFFFF, 550) : KUiDim);
    }

void CUiView::Art(TUiPainter& aP, const CUiItem* aItem, TInt x, TInt y, TInt s, TBool /*aRound*/)
    {
    if (!aItem) { ArtUrl(aP, KNullDesC8, 0, x, y, s); return; }
    ArtUrl(aP, *aItem->iThumb, aItem->iColor, x, y, s);
    }

void CUiView::RoundCorners(TUiPainter& aP, TInt x, TInt y, TInt w, TInt h, TInt r, TUint32 aBg)
    {
    // paint the outside of each corner arc in the background colour
    if (r < 2) return;
    for (TInt i = 0; i < r; i++)
        {
        // row i from the top edge: the arc starts at dx = r - sqrt(r^2 - (r-i)^2)
        TInt dy = r - i;
        TInt dx = 0;
        while ((r - dx) * (r - dx) + dy * dy > r * r && dx < r) dx++;
        if (dx <= 0) continue;
        aP.Rect(x, y + i, x + dx, y + i + 1, aBg);
        aP.Rect(x + w - dx, y + i, x + w, y + i + 1, aBg);
        aP.Rect(x, y + h - 1 - i, x + dx, y + h - i, aBg);
        aP.Rect(x + w - dx, y + h - 1 - i, x + w, y + h - i, aBg);
        }
    }

void CUiView::ArtWide(TUiPainter& aP, const CUiItem* aItem, TInt x, TInt y, TInt w, TInt aRadius,
                      TUint32 aBg)
    {
    TInt h = w * 9 / 16;
    CFbsBitmap* b = NULL;
    TPtrC8 url(KNullDesC8);
    if (aItem) url.Set(*aItem->iThumb);
    if (url.Length() && url.Left(4) != _L8("ico:"))
        {
        b = iThumbs->Get(url, CUiThumbs::Wide(w), iThumbFetch);
        if (!b && !iThumbFetch && !iThumbs->Failed(url)) iThumbMissed = ETrue;
        }
    if (b) aP.Image(b, x, y);
    else
        {
        TUint32 c = aItem && aItem->iColor ? aItem->iColor : KUiCard2;
        aP.Rect(x, y, x + w, y + h, c);
        aP.Icon(EIcVideo, x + w / 2, y + h / 2, Min(h / 3, U(40)), KUiDim);
        }
    if (aRadius > 0) RoundCorners(aP, x, y, w, h, aRadius, aBg);
    }

CUiCanvas* CUiView::CircleMask(TInt aSize)
    {
    TInt free = -1;
    for (TInt i = 0; i < KMasks; i++)
        {
        if (iCircleMask[i] && iCircleMask[i]->Size().iWidth == aSize) return iCircleMask[i];
        if (!iCircleMask[i] && free < 0) free = i;
        }
    if (free < 0) { free = KMasks - 1; delete iCircleMask[free]; iCircleMask[free] = NULL; }
    CUiCanvas* m = NULL;
    TRAPD(err, m = CUiCanvas::NewL(TSize(aSize, aSize), EGray2));
    if (err != KErrNone) return NULL;
    CFbsBitGc& gc = m->Gc();
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(KRgbBlack);
    gc.DrawRect(TRect(0, 0, aSize, aSize));
    gc.SetBrushColor(KRgbWhite);
    gc.SetPenStyle(CGraphicsContext::ESolidPen);
    gc.SetPenColor(KRgbWhite);
    gc.DrawEllipse(TRect(0, 0, aSize, aSize));
    iCircleMask[free] = m;
    return m;
    }

void CUiView::Avatar(TUiPainter& aP, const TDesC8* aUrl, const TDesC& aName, TInt x, TInt y, TInt d)
    {
    CFbsBitmap* b = NULL;
    if (aUrl && aUrl->Length() && aUrl->Left(4) != _L8("ico:"))
        {
        b = iThumbs->Get(*aUrl, d, iThumbFetch);
        if (!b && !iThumbFetch && !iThumbs->Failed(*aUrl)) iThumbMissed = ETrue;
        }
    CUiCanvas* m = b ? CircleMask(d) : NULL;
    if (b && m)
        {
        aP.Gc().BitBltMasked(TPoint(x, y), b, TRect(0, 0, d, d), m->Bitmap(), EFalse);
        return;
        }
    // a coloured disc with the first letter (Android's default channel picture)
    static const TUint32 KCols[] = { 0x5C6BC0, 0x26A69A, 0xEF6C00, 0x8E24AA, 0x43A047, 0xD81B60, 0x546E7A };
    TUint h = 0;
    for (TInt i = 0; i < aName.Length(); i++) h = h * 31 + aName[i];
    aP.Circle(x + d / 2, y + d / 2, d / 2, KCols[h % 7]);
    if (aName.Length())
        {
        TBuf<1> c;
        c.Append(TChar(TChar(aName[0]).GetUpperCase()));
        TInt sz = Max(10, d * 45 / 100);
        aP.TextCentre(x + d / 2, y + d / 2 - sz * 45 / 100, c, 0xFFFFFF, sz, ETrue);
        }
    }

void CUiView::Veil(CFbsBitGc& aGc, const TRect& aBox)
    {
    TRect b = aBox;
    b.Intersection(TRect(iSize));
    if (b.IsEmpty() || b.Height() > iVeilWhite->Size().iHeight) return;
    TRect src(TPoint(0, 0), b.Size());
    aGc.BitBltMasked(b.iTl, iVeilWhite->Bitmap(), src, iVeilMask->Bitmap(), EFalse);
    }

void CUiView::PlayButton(TUiPainter& aP, TInt cx, TInt cy, TInt aSize, TBool aBig, TUint32 aBg, TUint32 aFg)
    {
    TInt st = iModel.PlayState();
    TUint32 col = KUiFg;
    if (aBig) { aP.Circle(cx, cy, aSize / 2, aBg); col = aFg; }
    TInt is = aSize * (aBig ? 42 : 75) / 100;
    if (st == EUiPlaying) aP.Icon(EIcPause, cx, cy, is, col);
    else if (st == EUiLoading)
        {
        for (TInt k = -1; k <= 1; k++)
            aP.Circle(cx + k * aSize / 5, cy, Max(2, aSize * 6 / 100), col);
        }
    else aP.Icon(EIcPlay, cx + aSize * 4 / 100, cy, is, col);
    }

// ------------------------------------------------------------------ chrome
void CUiView::RenderTop()
    {
    iTopDirty = EFalse;
    CFbsBitGc& gc = iTop->Gc();
    gc.Reset();
    TUiPainter p(gc, *iFonts, W());
    TInt w = W(), hh = U(56);
    p.Rect(0, 0, w, hh, KUiBg);
    CUiPage* pg = TopPage();
    if (pg->Selecting())
        {
        // select mode: X, "3 selected", Select all / none
        p.Icon(EIcClose, U(28), hh / 2, U(20), KUiFg);
        TBuf<32> t;
        t.Format(_L("%d selected"), pg->SelCount());
        TInt px1 = SelPillX();
        p.TextFit(U(56), hh / 2 - U(11), t, KUiFg, U(18), px1 - U(64), ETrue);
        const TDesC& lab = pg->AllSelected() ? KSelNone() : KSelAll();
        p.RRect(px1, U(11), w - U(12), hh - U(11), U(17), 0x5A5A5A);
        p.RRect(px1 + 1, U(11) + 1, w - U(12) - 1, hh - U(11) - 1, U(17) - 1, KUiBg);
        p.TextCentre((px1 + w - U(12)) / 2, hh / 2 - U(8), lab, KUiFg, U(13));
        return;
        }
    TInt x = U(16);
    if (iStack.Count())
        {
        p.Icon(EIcBack, U(28), hh / 2, U(22), KUiFg);
        x = U(56);
        }
    if (pg->Type() == EPageSearch)
        {
        TInt bx1 = x, bx2 = w - U(52);
        p.RRect(bx1, U(9), bx2, hh - U(9), U(19), KUiChip);
        p.Icon(EIcSearch, bx1 + U(20), hh / 2, U(18), KUiSub);
        _LIT(KHint, "Search YouTube");
        if (pg->Query().Length())
            p.TextFit(bx1 + U(38), hh / 2 - U(9), pg->Query(), KUiFg, U(15), bx2 - bx1 - U(44));
        else
            p.Text(bx1 + U(38), hh / 2 - U(9), KHint, KUiDim, U(15));
        }
    else
        {
        if (!iStack.Count())
            {
            p.Icon(EIcLogo, x + U(16), hh / 2, U(22), KUiRed);
            _LIT(KName, "RetroTube");
            p.Text(x + U(36), hh / 2 - U(11), KName, KUiFg, U(20), ETrue);
            }
        else
            p.TextFit(x, hh / 2 - U(11), pg->Title(), KUiFg, U(20), w - x - U(100), ETrue);
        p.Icon(EIcSearch, w - U(70), hh / 2, U(22), KUiFg);
        }
    p.Icon(EIcMore, w - U(24), hh / 2, U(20), KUiFg);
    }

void CUiView::RenderBottom()
    {
    iBottomDirty = EFalse;
    CFbsBitGc& gc = iBottom->Gc();
    gc.Reset();
    TUiPainter p(gc, *iFonts, W());
    TInt w = W();
    TInt y1 = 0, y2 = U(52);
    const CUiItem* it = iModel.Current();
    if (it)
        {
        p.Rect(0, y1, w, y2, KUiMini);
        TInt dur = iModel.DurationMs();
        if (dur <= 0) dur = 1;
        TInt pos = Min(iModel.PositionMs(), dur);
        p.Rect(0, y1, w, y1 + U(2), 0x3A3A3A);
        p.Rect(0, y1, (TInt)((TInt64)w * pos / dur), y1 + U(2), KUiRed);
        TInt a = U(40);
        TInt ax = U(10), ay = y1 + (y2 - y1 - a) / 2;
        // the video's 16:9 picture, like the Android mini player
        TInt aw = a * 16 / 9;
        ArtWide(p, it, ax - U(4), ay, aw, U(4), KUiMini);
        a = aw - U(4);
        TInt tx = ax + a + U(10);
        TInt tw = w - tx - U(96);
        p.TextFit(tx, y1 + U(8), *it->iTitle, KUiFg, U(14), tw);
        TBuf<64> sub;
        TUint32 sc = KUiSub;
        TInt st = iModel.PlayState();
        if (st == EUiError) { sub.Copy(_L("Cannot play")); sc = KUiErr; }
        else if (st == EUiLoading)
            {
            TInt b = iModel.BufferingPercent();
            if (b >= 0) sub.Format(_L("Loading %d%%"), b);
            else sub.Copy(_L("Loading..."));
            }
        else sub.Copy((it->iArtist->Length() ? *it->iArtist : *it->iSub).Left(64));
        p.TextFit(tx, y1 + U(27), sub, sc, U(12), tw);
        TInt cy = (y1 + y2) / 2;
        PlayButton(p, w - U(70), cy, U(28), EFalse, KUiFg, KUiFg);
        p.Icon(EIcNext, w - U(24), cy, U(20), KUiFg);
        }
    // tabs
    TInt ty = U(52);
    p.Rect(0, ty, w, ty + U(56), KUiBar);
    p.Rect(0, ty, w, ty + 1, KUiLine);
    // Android tabs: outline icons, filled on the open tab, small labels under them
    _LIT(KHome, "Home"); _LIT(KSubs, "Subscriptions"); _LIT(KYou, "You");
    for (TInt i = 0; i < ETabCount; i++)
        {
        const TDesC& label = i == 0 ? KHome() : (i == 1 ? KSubs() : KYou());
        TBool on = iTab == i;
        TInt icon = i == 0 ? (on ? EIcHomeF : EIcHomeO) : (i == 1 ? (on ? EIcSubsF : EIcSubs) : (on ? EIcYouF : EIcYou));
        TInt x1 = w * i / ETabCount, x2 = w * (i + 1) / ETabCount;
        TUint32 col = KUiFg;
        TInt cx = (x1 + x2) / 2;
        p.Icon(icon, cx, ty + U(20), U(22), col);
        p.TextCentre(cx, ty + U(36), label, col, U(10));
        }
    }

// left edge of the Select all / none pill (select mode top bar)
TInt CUiView::SelPillX()
    {
    CUiPage* pg = TopPage();
    const TDesC& lab = pg->AllSelected() ? KSelNone() : KSelAll();
    return W() - U(12) - (iFonts->Font(U(13), EFalse)->TextWidthInPixels(lab) + U(28));
    }

TBool CUiView::ChromeHit(const TPoint& aPt, TUiAction& a)
    {
    a = TUiAction();
    TInt w = W(), hh = U(56);
    TInt x = aPt.iX, y = aPt.iY;
    if (y < hh && TopPage()->Selecting())
        {
        if (x < U(56)) { a.iType = EActBack; a.iBox = TRect(0, 0, U(56), hh); }
        else if (x >= SelPillX() - U(6)) { a.iType = EActSelect; a.iArg = 1; a.iBox = TRect(SelPillX(), U(11), w - U(12), hh - U(11)); }
        return ETrue;
        }
    if (y < hh)
        {
        CUiPage* pg = TopPage();
        TInt x0 = U(16);
        if (iStack.Count())
            {
            x0 = U(56);
            if (x < U(56)) { a.iType = EActBack; a.iBox = TRect(0, 0, U(56), hh); return ETrue; }
            }
        if (x >= w - U(46)) { a.iType = EActAppMenu; a.iBox = TRect(w - U(46), 0, w, hh); return ETrue; }
        if (pg->Type() == EPageSearch)
            {
            if (x >= x0 && x < w - U(52)) { a.iType = EActQuery; a.iBox = TRect(x0, U(9), w - U(52), hh - U(9)); }
            }
        else if (x >= w - U(94)) { a.iType = EActSearch; a.iBox = TRect(w - U(94), 0, w - U(46), hh); }
        return ETrue;
        }
    TInt tabs = H() - U(56);
    if (y >= tabs)
        {
        TInt i = x * ETabCount / w;
        if (i >= ETabCount) i = ETabCount - 1;
        a.iType = EActTab; a.iArg = i;
        a.iBox = TRect(w * i / ETabCount, tabs, w * (i + 1) / ETabCount, H());
        return ETrue;
        }
    if (HasMini() && y >= tabs - U(52))
        {
        TInt y1 = tabs - U(52);
        TInt bx = w - U(70);
        if (x >= w - U(46)) { a.iType = EActNext; a.iBox = TRect(w - U(46), y1, w, tabs); }
        else if (x >= bx - U(24) && x < bx + U(24)) { a.iType = EActToggle; a.iBox = TRect(bx - U(24), y1, bx + U(24), tabs); }
        else { a.iType = EActNowOpen; a.iBox = TRect(0, y1, bx - U(24), tabs); }
        return ETrue;
        }
    return EFalse;
    }

// ------------------------------------------------------------------ frames
void CUiView::KickIdle()
    {
    if (iTimer && iTimer->Running()) return;      // the frame end starts it
    if (iIdle && !iIdle->IsActive()) iIdle->Start(TCallBack(IdleCb, this));
    }

void CUiView::Redraw()
    {
    iDirty = ETrue;
    if (iIdle && iIdle->IsActive()) iIdle->Cancel();
    if (iTimer && !iTimer->Running()) iTimer->Start();
    }

void CUiView::Render()
    {
    CFbsBitGc& gc = iBack->Gc();
    TUiPainter p(gc, *iFonts, W());
    CUiScreen* s = Active();
    if (s->FullScreen())
        s->Draw(p, TRect(iSize));
    else
        {
        if (iTopDirty) RenderTop();
        if (iBottomDirty) RenderBottom();
        TRect c = ContentRect();
        s->Draw(p, c);
        gc.BitBlt(TPoint(0, 0), iTop->Bitmap());
        if (HasMini())
            gc.BitBlt(TPoint(0, H() - U(108)), iBottom->Bitmap());
        else
            gc.BitBlt(TPoint(0, H() - U(56)), iBottom->Bitmap(), TRect(0, U(52), W(), U(108)));
        if (iFingerDown && iChromeTouch && iChromeAct.iType != EActNone)
            Veil(gc, iChromeAct.iBox);
        }
    if (iToast && UiNowUs() < iToastUntil)
        {
        TInt s13 = U(13);
        TBuf<80> t;
        p.Fit(*iToast, s13, W() - U(48), EFalse, t);
        TInt tw = p.Width(t, s13);
        TInt y = H() - U(160);
        if (!iPlayerOpen && TopPage()->Selecting()) y -= U(64);    // above the select bar
        p.RRect((W() - tw) / 2 - U(14), y, (W() + tw) / 2 + U(14), y + U(34), U(17), 0x3A3A3A);
        p.Text((W() - tw) / 2, y + U(9), t, KUiFg, s13);
        }
    }

void CUiView::Frame()
    {
    HB_STAGE("frame");
    TInt64 now = UiNowUs();
    CUiScreen* s = Active();
    TBool anim = s->Animate(now);
    TBool busy = anim || s->Busy() || iFingerDown;
    TInt64 renderUs = -1;
    if (iDirty || anim)
        {
        iDirty = EFalse;
        TInt64 t0 = UiNowUs();
        if (!iFirstDrawn) UiLog(_L("boot: first draw"));
        HB_STAGE("frame render");
        Render();
        HB_STAGE("frame drawnow");
        DrawNow();
        gHbFrames++;
        if (!iFirstDrawn) { iFirstDrawn = ETrue; UiLog(_L("boot: first draw done")); }
        renderUs = UiNowUs() - t0;
        }
    if (busy) Stats(now, renderUs);
    iThumbs->SetPaused(busy);
    if (!busy && !iDirty)
        {
        iTimer->Stop();
        StatsFlush(now, ETrue);
        if (!iIdle->IsActive()) iIdle->Start(TCallBack(IdleCb, this));
        }
    HB_STAGE("frame done");
    }

TInt CUiView::IdleCb(TAny* aSelf)
    {
    CUiView* v = static_cast<CUiView*>(aSelf);
    if (v->iTimer->Running()) return 0;
    HB_STAGE("idle prerender");
    gHbIdle++;
    TInt more = v->Active()->Idle() ? 1 : 0;
    HB_STAGE("idle done");
    return more;
    }

void CUiView::Stats(TInt64 aNow, TInt64 aRenderUs)
    {
    if (!iAnimating)
        {
        iAnimating = ETrue;
        iStatStart = aNow;
        iLastFrame = 0;
        iStatFrames = 0;
        iStatWorst = 0;
        iStatRender = 0;
        iStatRenderWorst = 0;
        iStatTiles = 0;
        iStatGapSum = 0;
        iStatGaps = 0;
        }
    if (aRenderUs < 0) { iLastFrame = 0; return; }     // nothing to draw this tick
    if (iLastFrame > 0)
        {
        TInt64 gap = aNow - iLastFrame;
        if (gap > iStatWorst) iStatWorst = gap;
        iStatGapSum += gap;
        iStatGaps++;
        }
    iLastFrame = aNow;
    iStatFrames++;
    iStatRender += aRenderUs;
    if (aRenderUs > iStatRenderWorst) iStatRenderWorst = aRenderUs;
    if (aNow - iStatStart >= KStatPeriodUs) StatsFlush(aNow, EFalse);
    }

void CUiView::StatsFlush(TInt64 aNow, TBool aFinal)
    {
    if (!iAnimating) return;
    TInt ms = (TInt)((aNow - iStatStart) / 1000);
    if (iStatGaps > 0 && iStatGapSum > 0)
        {
        // fps from the gaps between back-to-back frames (a finger resting on
        // the screen draws nothing and does not count)
        TInt fps10 = (TInt)((TInt64)iStatGaps * 10000000 / iStatGapSum);
        _LIT(KEnd, " (end)");
        const TDesC* tail = aFinal ? &KEnd() : &KNullDesC();
        UiLog(_L("frames: %d in %d ms, %d.%d fps, worst gap %d ms, render avg %d us max %d us%S"),
              iStatFrames, ms, fps10 / 10, fps10 % 10, (TInt)(iStatWorst / 1000),
              (TInt)(iStatRender / iStatFrames), (TInt)iStatRenderWorst, tail);
        }
    iStatStart = aNow;
    iStatFrames = 0;
    iStatWorst = 0;
    iStatRender = 0;
    iStatRenderWorst = 0;
    iStatGapSum = 0;
    iStatGaps = 0;
    if (aFinal) iAnimating = EFalse;
    }

// ------------------------------------------------------------------ CCoeControl
void CUiView::Draw(const TRect& /*aRect*/) const
    {
    CWindowGc& gc = SystemGc();
    if (iBack) gc.BitBlt(TPoint(0, 0), iBack->Bitmap());
    }

void CUiView::SizeChanged()
    {
    if (!iBack) return;
    TSize s = Size();
    if (s == iSize || s.iWidth == 0) return;
    UiLog(_L("view: size changed to %dx%d"), s.iWidth, s.iHeight);
    // the layout is portrait-only (AppUi locks it); keep the buffers in step
    iSize = s;
    TRAP_IGNORE(CreateBuffersL());
    Redraw();
    }

void CUiView::HandleResourceChange(TInt aType)
    {
    CCoeControl::HandleResourceChange(aType);
    if (aType == KEikDynamicLayoutVariantSwitch) SetExtentToWholeScreen();
    }

void CUiView::HandlePointerEventL(const TPointerEvent& aEvent)
    {
    HB_STAGE("pointer");
    TInt64 t = UiNowUs();
    TPoint pt = aEvent.iPosition;
    switch (aEvent.iType)
        {
    case TPointerEvent::EButton1Down:
        iFingerDown = ETrue;
        iDownPt = pt;
        iChromeTouch = !Active()->FullScreen() && ChromeHit(pt, iChromeAct);
        if (!iChromeTouch) Active()->PointerDown(pt, t);
        Redraw();
        break;
    case TPointerEvent::EDrag:
        if (!iFingerDown) break;
        if (iChromeTouch)
            {
            if (iChromeAct.iType != EActNone && (Abs(pt.iX - iDownPt.iX) > U(10) || Abs(pt.iY - iDownPt.iY) > U(10)))
                { iChromeAct.iType = EActNone; Redraw(); }
            }
        else Active()->PointerDrag(pt, t);
        break;
    case TPointerEvent::EButton1Up:
        if (!iFingerDown) break;
        iFingerDown = EFalse;
        if (iChromeTouch)
            {
            iChromeTouch = EFalse;
            TUiAction a = iChromeAct;
            iChromeAct.iType = EActNone;
            if (a.iType != EActNone) DoAction(a);
            }
        else Active()->PointerUp(pt, t);
        Redraw();
        break;
    default:
        break;
        }
    }

TKeyResponse CUiView::OfferKeyEventL(const TKeyEvent& aKey, TEventCode aType)
    {
    if (aType != EEventKey) return EKeyWasNotConsumed;
    switch (aKey.iCode)
        {
    case EKeyUpArrow:
    case EKeyDownArrow:
        if (Active()->Key(aKey.iCode == EKeyUpArrow ? EStdKeyUpArrow : EStdKeyDownArrow)) return EKeyWasConsumed;
        break;
    case EKeyDevice3:
    case EKeyEnter:
        iModel.Command(ECmdToggle, NULL, 0);
        return EKeyWasConsumed;
    case EKeyBackspace:
    case EKeyEscape:
        Back();
        Redraw();
        return EKeyWasConsumed;
    default:
        break;
        }
    return EKeyWasNotConsumed;
    }

// ------------------------------------------------------------------ model / thumbs
void CUiView::ModelChanged(TInt aWhat, TInt aFeed)
    {
    HB_STAGE("model changed");
    for (TInt i = 0; i < ETabCount; i++) iRoots[i]->ModelChanged(aWhat, aFeed);
    for (TInt i = 0; i < iStack.Count(); i++) iStack[i]->ModelChanged(aWhat, aFeed);
    iPlayer->ModelChanged(aWhat, aFeed);
    if (aWhat & (EChgPlayer | EChgPosition)) iBottomDirty = ETrue;
    if (aWhat & EChgPlayer) iTopDirty = ETrue;
    if (aWhat & EChgPosition)
        {
        // a 1 s tick: only draw when something on screen shows it
        if (iPlayerOpen || HasMini()) Redraw();
        }
    else
        Redraw();
    }

void CUiView::ThumbReady(const TDesC8& aUrl)
    {
    HB_STAGE("thumb ready");
    for (TInt i = 0; i < ETabCount; i++) iRoots[i]->ThumbReady(aUrl);
    for (TInt i = 0; i < iStack.Count(); i++) iStack[i]->ThumbReady(aUrl);
    iPlayer->ThumbReady(aUrl);
    iWatch->ThumbReady(aUrl);
    const CUiItem* cur = iModel.Current();
    if (cur && *cur->iThumb == aUrl) iBottomDirty = ETrue;
    Redraw();
    }
