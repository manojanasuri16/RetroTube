// ui_engine: the parts every screen uses.
//  TUiScroller  kinetic scrolling (velocity from the last 100 ms of the finger,
//               friction 4% left after 1 s like pys60, clamped at the edges)
//  CUiTiles     content cache: the scrollable content is painted once into
//               fixed-height tile bitmaps and only blitted while scrolling
//  CUiStrip     a sideways-scrolling row (cards, chips) painted once into one
//               wide bitmap
//  CUiScreen    what the view hosts (pages, the player)
//  CUiFrameTimer 16.7 ms frame clock on RTimer::HighRes (runs only while needed)
#ifndef UI_ENGINE_H
#define UI_ENGINE_H
#include <e32base.h>
#include "ui_gfx.h"
#include "ui_model.h"

class CUiView;

// ------------------------------------------------------------------ scroller
class TUiScroller
    {
public:
    TUiScroller();
    void SetMax(TInt aMax);
    TInt Max() const { return iMax; }
    TInt Pos() const { return (TInt)iPos; }
    void SetPos(TInt aPos);
    // a touch; returns ETrue when it stopped a fast fling (that touch is no tap)
    TBool Down(TInt64 aT, TInt aC);
    void Drag(TInt64 aT, TInt aC);       // finger at coordinate aC (content moves with it)
    void Up(TInt64 aT, TInt aC);         // maybe starts a fling
    TBool Step(TInt64 aT);               // advance a fling/animation; ETrue while moving
    void AnimateTo(TInt aPos, TInt64 aT);// eased scroll (lyrics follow)
    TBool Moving() const { return iFling || iToTarget; }
    void Stop() { iFling = EFalse; iToTarget = EFalse; }
private:
    enum { KTrail = 8 };
    void Clamp();
    TInt64 iT[KTrail];
    TInt iC[KTrail];
    TInt iN;
    TReal iPos;
    TReal iVel;          // px/s, positive = content position grows
    TInt iMax;
    TInt iLastC;
    TInt64 iStepT;
    TBool iFling;
    TBool iToTarget;
    TInt iTarget;
    };

// ------------------------------------------------------------------ tiles
class MUiContent
    {
public:
    // paint content rows [aY0, aY1) in content coordinates (the gc origin is set)
    virtual void PaintContent(TUiPainter& aP, TInt aY0, TInt aY1) = 0;
    // around each tile: may thumbnails be fetched for it (only near the view); TileEnd returns
    // ETrue when thumbnails were left out (the tile is painted again once it comes near)
    virtual void TileBegin(TBool /*aFetchThumbs*/) {}
    virtual TBool TileEnd() { return EFalse; }
    };

class CUiTiles : public CBase
    {
public:
    static CUiTiles* NewL(TInt aW, TInt aTileH, TInt aSlots, TDisplayMode aMode,
                          CUiFonts& aFonts, MUiContent& aContent);
    ~CUiTiles();
    void SetBg(TUint32 aBg) { if (aBg != iBg) { iBg = aBg; InvalidateAll(); } }
    void InvalidateAll();
    void Invalidate(TInt aY0, TInt aY1);
    // blit content [aScroll, aScroll + view height) into aView of aDst
    void Blit(CFbsBitGc& aDst, TInt aScroll, const TRect& aView);
    // render one missing tile near the view; EFalse when all near tiles are ready
    TBool Prerender(TInt aScroll, TInt aViewH, TInt aTotal);
    TInt Rendered() const { return iRendered; }
    TInt TileH() const { return iTileH; }
private:
    struct TSlot { TInt iTile; TBool iValid; TBool iMissing; TUint32 iUse; CUiCanvas* iCanvas; };
    void Window(TInt aScroll, TInt aViewH);
    TBool Present(TInt aTile, TBool aNeedThumbs);
    CUiTiles(CUiFonts& aFonts, MUiContent& aContent) : iFonts(aFonts), iContent(aContent) {}
    TInt SlotFor(TInt aTile, TBool aRender);
    void RenderTile(TSlot& aSlot, TInt aTile);
    CUiFonts& iFonts;
    MUiContent& iContent;
    RArray<TSlot> iSlots;
    TInt iW;
    TInt iTileH;
    TUint32 iBg;
    TUint32 iClock;
    TInt iRendered;
    TInt iFetchFirst, iFetchLast;    // tiles whose thumbnails may be fetched (view + about a screen)
    TInt iKeepFirst, iKeepLast;      // tiles worth keeping (never more than the slots)
    TInt iLastScroll;
    TInt iIdleRuns;                  // prerenders since the last change (runaway guard)
    TBool iGaveUp;
    };

// ------------------------------------------------------------------ strip
class MUiStripContent
    {
public:
    virtual void PaintStrip(TUiPainter& aP, TInt aId, TInt aW, TInt aH) = 0;
    };

class CUiStrip : public CBase
    {
public:
    CUiStrip(TInt aId, TInt aContentW, TInt aH) : iId(aId), iW(aContentW), iH(aH), iDirty(ETrue),
        iCanvas(NULL), iMissing(EFalse), iFetchX0(0), iFetchX1(0) {}
    ~CUiStrip() { delete iCanvas; }
    // ensures the bitmap is painted; aViewW = screen width
    void Prepare(TDisplayMode aMode, CUiFonts& aFonts, MUiStripContent& aSrc, TInt aScreenW, TUint32 aBg);
    void Blit(CFbsBitGc& aDst, TInt aX, TInt aY, TInt aViewW);
    void Free() { delete iCanvas; iCanvas = NULL; iDirty = ETrue; }
    TInt iId;
    TInt iW;
    TInt iH;
    TBool iDirty;
    TUiScroller iScroll;
    CUiCanvas* iCanvas;
    TBool iMissing;          // cards outside [iFetchX0, iFetchX1) were painted without their thumbnails
    TInt iFetchX0, iFetchX1;
    };

// ------------------------------------------------------------------ actions
enum TUiActType
    {
    EActNone = 0, EActBack, EActTab, EActSearch, EActQuery, EActAppMenu, EActOpen, EActItemMenu,
    EActToggle, EActNext, EActPrev, EActNowOpen, EActNowClose, EActNowTab, EActSeek, EActLike,
    EActDislike, EActShuffle, EActRepeat, EActVol, EActJump, EActQMenu, EActLib, EActChip,
    EActFilter, EActShelfMore, EActPlayAll, EActRetry, EActRecent, EActSetting, EActPlayerMenu,
    EActMore, EActNop,
    EActSort,          // track list sort chip (arg = TUiSort)
    EActSelect,        // arg 0: select mode on/off, 1: select all / none
    EActSelRow,        // select mode: toggle a row (arg = index in the page's own list)
    EActBulk,          // arg = TUiBulk on the selected songs, KBulkAll: download every song
    EActWatchBtn,      // watch screen: arg = TUiWatchBtn
    EActWatchOpen      // watch screen: play up next arg (index)
    };

class TUiAction
    {
public:
    TUiAction() : iType(EActNone), iItem(NULL), iList(NULL), iShelf(NULL), iArg(0) {}
    TInt iType;
    const CUiItem* iItem;
    const RPointerArray<CUiItem>* iList;   // context list for EActOpen (iArg = index)
    const CUiShelf* iShelf;
    TInt iArg;
    TRect iBox;                            // screen box for the pressed look
    };

// ------------------------------------------------------------------ screens
class CUiScreen : public CBase
    {
public:
    CUiScreen(CUiView& aView) : iView(aView) {}
    virtual TBool FullScreen() const { return EFalse; }
    // compose this screen's part of the frame into aArea of the back buffer
    virtual void Draw(TUiPainter& aP, const TRect& aArea) = 0;
    virtual TBool Animate(TInt64 /*aNow*/) { return EFalse; }   // ETrue: wants more frames
    virtual void PointerDown(const TPoint& aPt, TInt64 aT) = 0;
    virtual void PointerDrag(const TPoint& aPt, TInt64 aT) = 0;
    virtual void PointerUp(const TPoint& aPt, TInt64 aT) = 0;
    virtual TBool Key(TInt /*aScan*/) { return EFalse; }
    virtual void ModelChanged(TInt /*aWhat*/, TInt /*aFeed*/) {}
    virtual void ThumbReady(const TDesC8& /*aUrl*/) {}
    virtual TBool Idle() { return EFalse; }        // background prerendering
    virtual void Activated() {}
    virtual void Deactivated() {}
    virtual TBool Busy() const { return EFalse; }  // finger down / moving
    virtual const TDesC& Title() const { return KNullDesC; }
protected:
    CUiView& iView;
    };

// ------------------------------------------------------------------ frame timer
class MUiFrameClient
    {
public:
    virtual void Frame() = 0;
    };

class CUiFrameTimer : public CActive
    {
public:
    static CUiFrameTimer* NewL(MUiFrameClient& aClient, TInt aPeriodUs);
    ~CUiFrameTimer();
    void Start();
    void Stop();
    TBool Running() const { return iRunning; }
private:
    CUiFrameTimer(MUiFrameClient& aClient, TInt aPeriodUs);
    void Schedule();
    void RunL();
    void DoCancel();
    MUiFrameClient& iClient;
    RTimer iTimer;
    TInt iPeriod;
    TInt64 iNext;
    TBool iRunning;
    };
#endif
