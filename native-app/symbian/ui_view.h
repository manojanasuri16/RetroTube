// ui_view: the one full-screen control. Owns the back buffer (a CWsBitmap the
// frame is composed into, then one BitBlt to the window), the frame clock,
// frame stats, the chrome (top bar, mini player, bottom tabs: cached bitmaps),
// the screens (three tab roots, a page stack, the player overlay) and the
// pressed look / toast. Screens ask it for fonts, thumbnails, the model.
#ifndef UI_VIEW_H
#define UI_VIEW_H
#include <coecntrl.h>
#include <f32file.h>
#include "ui_engine.h"
#include "ui_thumbs.h"

class CUiPage;
class CUiPlayer;
class CUiWatch;
class CIdle;

enum TUiTab { ETabHome = 0, ETabExplore, ETabLibrary, ETabCount };

class CUiView : public CCoeControl, public MUiFrameClient, public MUiModelObserver,
                public MUiThumbsObserver, public MUiHost
    {
public:
    static CUiView* NewL(MUiModel& aModel, MUiThumbSource* aThumbSource, RFs& aFs);
    ~CUiView();
    CUiThumbs& Thumbs() { return *iThumbs; }
    // start screen: the 60-row scroll test over Home (milestone A)
    void ShowBenchL();

    // ---- services for the screens
    TInt W() const { return iSize.iWidth; }
    TInt H() const { return iSize.iHeight; }
    TInt U(TInt v) const { return v * iSize.iWidth / 360; }
    CUiFonts& Fonts() { return *iFonts; }
    TDisplayMode Mode() const { return iMode; }
    MUiModel& Model() { return iModel; }
    TRect ContentRect() const;
    void Redraw();                   // a frame soon (the clock runs until nothing moves)
    void ChromeChanged() { iTopDirty = ETrue; iBottomDirty = ETrue; Redraw(); }
    void DoAction(const TUiAction& aAct);
    void Toast(const TDesC& aText);
    // thumbnail or placeholder in an s x s square
    void Art(TUiPainter& aP, const CUiItem* aItem, TInt x, TInt y, TInt s, TBool aRound = ETrue);
    void ArtUrl(TUiPainter& aP, const TDesC8& aUrl, TUint32 aColor, TInt x, TInt y, TInt s);
    // a w x w*9/16 thumbnail (centre 16:9 of the picture) or placeholder; aRadius > 0
    // rounds the corners into aBg
    void ArtWide(TUiPainter& aP, const CUiItem* aItem, TInt x, TInt y, TInt w, TInt aRadius = 0,
                 TUint32 aBg = 0);
    // a round channel picture of diameter d at x, y: the item's avatar (or its
    // thumbnail when aUseThumb), else a coloured circle with the first letter of aName
    void Avatar(TUiPainter& aP, const TDesC8* aUrl, const TDesC& aName, TInt x, TInt y, TInt d);
    // painting far from the view: draw cached thumbnails only, note what was left out
    void SetThumbFetch(TBool aFetch) { iThumbFetch = aFetch; if (aFetch) iThumbMissed = EFalse; }
    void BeginThumbScope(TBool aFetch) { iThumbFetch = aFetch; iThumbMissed = EFalse; }
    TBool ThumbMissed() const { return iThumbMissed; }
    void KickIdle();                 // background work waiting (tiles to paint again)
    // 25% white veil over a box (the pressed look)
    void Veil(CFbsBitGc& aGc, const TRect& aBox);
    void PlayButton(TUiPainter& aP, TInt cx, TInt cy, TInt aSize, TBool aBig, TUint32 aBg, TUint32 aFg);
    TBool HasMini();
    // MUiHost (the model's way back into the UI)
    void HostToast(const TDesC& aText);
    void HostListL(const TDesC& aTitle, const TDesC& aEmpty, RPointerArray<CUiItem>& aItems,
                   TInt aKey, TBool aReplace);
    void HostOpenL(TInt aPageType, const CUiItem* aItem);
    void HostRefresh();
    void HostBack();
    void HostExit();
    void HostWatch(const CUiWatchInfo* aInfo);
    MVideoPanel* HostVideoPanel();
    TInt HostPageType();
    TInt HostPageKey();
    void PushL(CUiPage* aPage);      // takes ownership
    void Back();
    void Exit();
private:
    CUiView(MUiModel& aModel, RFs& aFs);
    void ConstructL(MUiThumbSource* aThumbSource);
    // CCoeControl
    void Draw(const TRect& aRect) const;
    void SizeChanged();
    void HandlePointerEventL(const TPointerEvent& aEvent);
    TKeyResponse OfferKeyEventL(const TKeyEvent& aKey, TEventCode aType);
    void HandleResourceChange(TInt aType);
    // MUiFrameClient
    void Frame();
    // MUiModelObserver
    void ModelChanged(TInt aWhat, TInt aFeed);
    // MUiThumbsObserver
    void ThumbReady(const TDesC8& aUrl);

    CUiScreen* Active();
    CUiPage* TopPage();
    void Render();
    void RenderTop();
    void RenderBottom();
    TBool ChromeHit(const TPoint& aPt, TUiAction& aAct);
    TInt SelPillX();
    void SetTab(TInt aTab);
    void OpenPlayer(TBool aOpen);
    void QueryL();
    void Stats(TInt64 aNow, TInt64 aRenderUs);
    void StatsFlush(TInt64 aNow, TBool aFinal);
    void CreateBuffersL();
    static TInt IdleCb(TAny* aSelf);
    static TInt ToastCb(TAny* aSelf);

    MUiModel& iModel;
    RFs& iFs;
    TSize iSize;
    TDisplayMode iMode;
    CUiCanvas* iBack;
    CUiCanvas* iFontCanvas;     // fonts come from this (lives as long as the view)
    CUiFonts* iFonts;
    CUiCanvas* iTop;
    CUiCanvas* iBottom;
    CUiCanvas* iVeilWhite;
    CUiCanvas* iVeilMask;       // EGray256 at 0x40
    enum { KMasks = 4 };
    CUiCanvas* iCircleMask[KMasks];   // EGray2 white discs for round avatars, by size
    CUiCanvas* CircleMask(TInt aSize);
    void RoundCorners(TUiPainter& aP, TInt x, TInt y, TInt w, TInt h, TInt r, TUint32 aBg);
    TBool iTopDirty;
    TBool iBottomDirty;
    CUiThumbs* iThumbs;
    CUiFrameTimer* iTimer;
    CIdle* iIdle;
    CPeriodic* iToastTimer;

    CUiPage* iRoots[ETabCount];
    RPointerArray<CUiPage> iStack;
    CUiPlayer* iPlayer;
    CUiWatch* iWatch;           // the list under the video on the watch screen
    TBool iPlayerOpen;
    TInt iTab;

    // chrome touch
    TBool iFingerDown;
    TBool iChromeTouch;
    TUiAction iChromeAct;
    TPoint iDownPt;
    TBool iDirty;
    TBool iFirstDrawn;     // boot log: first frame drawn

    HBufC* iToast;
    TInt64 iToastUntil;
    TBool iThumbFetch;
    TBool iThumbMissed;

    // frame stats (logged every 2 s while animating)
    TInt64 iStatStart;
    TInt64 iLastFrame;
    TInt iStatFrames;
    TInt64 iStatWorst;
    TInt64 iStatRender;
    TInt64 iStatRenderWorst;
    TInt iStatTiles;
    TInt64 iStatGapSum;
    TInt iStatGaps;
    TBool iAnimating;
    };
#endif
