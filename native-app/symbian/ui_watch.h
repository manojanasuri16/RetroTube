// ui_watch: the list under the video on the watch screen, laid out like the Android
// YouTube app: the title (a tap shows the description), "views . age", the channel row
// with its picture and the Subscribe button, a sideways row of round buttons (like,
// dislike, download, background play, save, quality), the comments box, then "Up next"
// with the autoplay switch and the next videos as big cards. The comments open in the
// list's place (a header with a close button), so the video plays on above them.
// It paints into its own bitmap (tiles, like the pages) on its own frame clock, and the
// video screen (CVideoScreen, a separate window above the view) blits that bitmap.
// Taps go to the model as EActWatchBtn / EActWatchOpen.
#ifndef UI_WATCH_H
#define UI_WATCH_H
#include "ui_engine.h"
#include "ui_video.h"

class CUiView;

class CUiWatch : public CBase, public MUiContent, public MUiFrameClient, public MVideoPanel
    {
public:
    static CUiWatch* NewL(CUiView& aView);
    ~CUiWatch();
    void SetInfo(const CUiWatchInfo* aInfo);     // what to show changed (NULL: no video)
    void ThumbReady(const TDesC8& aUrl);
    // MVideoPanel
    void PanelAttach(MVideoPanelHost* aHost);
    void PanelResize(const TSize& aSize);
    CFbsBitmap* PanelBitmap();
    void PanelPointer(TInt aType, const TPoint& aPt);
    CFbsBitmap* PanelPoster(TInt aW);
    CUiFonts* PanelFonts();
    TDisplayMode PanelMode();
    // MUiContent
    void PaintContent(TUiPainter& aP, TInt aY0, TInt aY1);
    void TileBegin(TBool aFetchThumbs);
    TBool TileEnd();
    // MUiFrameClient
    void Frame();
private:
    enum TRowKind { ERowTitle = 0, ERowDesc, ERowChannel, ERowPills, ERowComments, ERowNextHead,
                    ERowCard, ERowMsg, ERowComHead, ERowComment, ERowComMsg };
    struct TRow { TInt iKind; TInt iY; TInt iH; TInt iArg; };
    struct TPill { TInt iBtn; TInt iX; TInt iW; };
    CUiWatch(CUiView& aView);
    void ConstructL();
    void Free();
    void BuildL();
    void BuildCommentsL(TUiPainter& aP);
    TInt CommentLines(TUiPainter& aP, const CUiItem& aIt, TBool aDraw, TInt y);
    void PaintComHead(TUiPainter& aP, TInt y);
    void PaintComment(TUiPainter& aP, const CUiItem& aIt, TInt y);
    void PaintComMsg(TUiPainter& aP, TInt y);
    const CUiItem* CommentItem(TInt aK) const;
    void Rebuild();
    void Kick();
    void Render();
    TInt U(TInt v) const;
    TInt ViewH() const { return iSize.iHeight; }
    const CUiItem* NextItem(TInt aK) const;
    TInt RowAt(TInt aContentY) const;
    // the press under a point (panel coordinates): row index, the action, its box
    TBool Hit(const TPoint& aPt, TInt& aRow, TInt& aAct, TInt& aArg, TRect& aBox);
    void Act(TInt aAct, TInt aArg);
    void PaintTitle(TUiPainter& aP, TInt y);
    void PaintDesc(TUiPainter& aP, TInt y);
    void PaintChannel(TUiPainter& aP, TInt y);
    void PaintPills(TUiPainter& aP, TInt y);
    void PaintComments(TUiPainter& aP, TInt y);
    void PaintNextHead(TUiPainter& aP, TInt y);
    void PaintCard(TUiPainter& aP, const CUiItem& aIt, TInt y);
    void SubscribeBox(TInt y, TRect& aBox);
    void SubsShort(TDes& aOut) const;
    void MetaLine(TDes& aOut) const;
    TInt DescLines(TUiPainter& aP, TBool aDraw, TInt y);

    CUiView& iView;
    const CUiWatchInfo* iInfo;      // the model's (NULL: no video)
    HBufC8* iShownId;               // the video the layout is for (scroll resets on a new one)
    MVideoPanelHost* iHost;
    TSize iSize;
    CUiCanvas* iCanvas;
    CUiTiles* iTiles;
    CUiFrameTimer* iTimer;
    TUiScroller iScroll;
    TUiScroller iPillScroll;
    RArray<TRow> iRows;
    RArray<TPill> iPills;
    TInt iPillsW;
    TInt iTotal;
    TBool iExpanded;                // the description shows
    TBool iShowingComments;         // the comments are in the list's place
    TInt iMainScroll;               // where the list was before them
    TBool iDirty;
    // touch
    TBool iDown;
    TPoint iDownPt;
    TInt64 iDownT;
    TInt iDrag;                     // 0 none yet, 1 the list, 2 the button row
    TBool iStopped;
    TInt iPressAct;                 // -1 none
    TInt iPressArg;
    TRect iPressBox;                // content coordinates (x panel)
    TBool iPressInPills;
    };
#endif
