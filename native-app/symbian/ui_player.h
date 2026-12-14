// ui_player: the full-screen now-playing overlay (pys60 draw_now/draw_player/
// draw_now_tab): background tinted from the art colour, big art, title, like
// pill, seek bar, controls, volume; tabs UP NEXT / LYRICS / RELATED with a
// scrolling list (cached tiles) between a compact header and footer.
// Everything that does not move is painted once into iStatic; a frame is one
// blit of it plus the seek bar (and the list tiles on the tabs).
#ifndef UI_PLAYER_H
#define UI_PLAYER_H
#include "ui_engine.h"

class CUiView;

enum TUiNowTab { ENowPlayer = 0, ENowQueue, ENowLyrics, ENowRelated };

class CUiPlayer : public CUiScreen, public MUiContent
    {
public:
    static CUiPlayer* NewL(CUiView& aView);
    ~CUiPlayer();
    void SetTab(TInt aTab);
    TInt Tab() const { return iTab; }
    // CUiScreen
    TBool FullScreen() const { return ETrue; }
    void Draw(TUiPainter& aP, const TRect& aArea);
    TBool Animate(TInt64 aNow);
    void PointerDown(const TPoint& aPt, TInt64 aT);
    void PointerDrag(const TPoint& aPt, TInt64 aT);
    void PointerUp(const TPoint& aPt, TInt64 aT);
    TBool Key(TInt aScan);
    void ModelChanged(TInt aWhat, TInt aFeed);
    void ThumbReady(const TDesC8& aUrl);
    TBool Idle();
    void Activated();
    void Deactivated();
    TBool Busy() const;
    // MUiContent (the tab list)
    void PaintContent(TUiPainter& aP, TInt aY0, TInt aY1);
private:
    CUiPlayer(CUiView& aView) : CUiScreen(aView) {}
    void ConstructL();
    TUint32 Grad(TInt y) const;
    void UpdateTint();
    void RenderStaticL();
    void DrawSeek(TUiPainter& aP);
    TBool Hit(const TPoint& aPt, TUiAction& aAct);
    void BuildList();
    void ListItem(TUiPainter& aP, const CUiItem& aIt, TInt y, TInt bh, TUint32 aSub, TBool aCur);
    TInt ListTop() const { return iTab == ENowPlayer ? 0 : iTopH; }
    TInt ListBottom() const { return iBottomY; }
    void FollowLyrics(TBool aAnimate);
    TInt CurrentLine() const;

    TInt iTab;
    TUint32 iTint;
    CUiCanvas* iStatic;
    TBool iStaticDirty;
    CUiTiles* iTiles;
    TUiScroller iScroll;
    TBool iVisible;
    TInt iTopH;           // tab list top
    TInt iBottomY;        // tab list bottom
    TInt iSeekY;          // seek bar centre
    TInt iCtrlY;          // controls centre
    // list (queue rows / lyrics lines / related blocks)
    RArray<TInt> iRowY;   // content y of each row
    RArray<TInt> iRowH;
    RArray<TInt> iRowKind;    // 0 head, 1 item, 2 lyric line, 3 title, 4 message
    RPointerArray<CUiItem> iRowItem;   // not owned (NULL for others)
    RArray<TInt> iRowArg;
    TInt iTotal;
    TInt iCurLine;
    TBool iLyrAuto;
    // touch
    TBool iDown;
    TPoint iDownPt;
    TInt64 iDownT;
    TBool iDragging;
    TBool iListTouch;
    TBool iSeeking;
    TInt iSeekMs;
    TBool iStopped;
    TUiAction iPress;
    };
#endif
