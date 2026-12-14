// ui_gfx: theme colours, font cache, painter over CFbsBitGc, vector icons.
// Port of the Painter/icon() parts of ../pys60/ui.py. Font sizes in pixels,
// y = top of the text line (like the Python painter).
#ifndef UI_GFX_H
#define UI_GFX_H
#include <e32base.h>
#include <gdi.h>
#include <fbs.h>
#include <bitdev.h>
#include <bitstd.h>

// ---- theme (0xRRGGBB), same values as pys60/ui.py
// the Android YouTube dark theme
const TUint32 KUiBg    = 0x0F0F0F;
const TUint32 KUiBar   = 0x0F0F0F;
const TUint32 KUiChip  = 0x272727;
const TUint32 KUiMini  = 0x212121;
const TUint32 KUiCard  = 0x1C1C1C;
const TUint32 KUiCard2 = 0x2C2C2C;
const TUint32 KUiLine  = 0x272727;
const TUint32 KUiFg    = 0xF1F1F1;
const TUint32 KUiSub   = 0xAAAAAA;
const TUint32 KUiDim   = 0x717171;
const TUint32 KUiAcc   = 0x3EA6FF;      // links, the video playing now
const TUint32 KUiRed   = 0xFF0000;      // logo, progress bars, LIVE
const TUint32 KUiErr   = 0xFF7A7A;
const TUint32 KUiTint  = 0x4A3A30;

inline TRgb UiRgb(TUint32 c) { return TRgb((c >> 16) & 255, (c >> 8) & 255, c & 255); }
TUint32 UiBlend(TUint32 c1, TUint32 c2, TInt aPermille);   // c1*(1-a)+c2*a, a in 1/1000
TUint32 UiScale(TUint32 c, TInt aPermille);

enum TUiIcon
    {
    EIcNone = 0, EIcPlay, EIcPause, EIcNext, EIcPrev, EIcSearch, EIcBack, EIcDown,
    EIcGear, EIcPerson, EIcMore, EIcHomeO, EIcExploreO, EIcLibraryO, EIcHeart, EIcHeartOn,
    EIcQueue, EIcShuffle, EIcPlus, EIcMinus, EIcRepeat, EIcRepeat1, EIcThumbUp, EIcThumbUpOn,
    EIcThumbDown, EIcClose, EIcLogo, EIcVideo, EIcLibrary, EIcDl,
    EIcHomeF, EIcSubs, EIcSubsF, EIcYou, EIcYouF,    // Android tab icons, outline and filled (F)
    EIcRewind, EIcFull, EIcFullExit                  // video controls: back 10 s, full screen in / out
    };

class CUiCanvas;
class TUiPainter;

// Smooth (anti-aliased) edges: the bitmap context draws circles, rounded corners and
// slanted lines with hard stair-step edges. These are 256-level coverage masks, made once
// per size (4 x 4 samples a pixel) and kept; a shape is painted by blitting its colour
// through the mask.
class CUiShapes : public CBase
    {
public:
    CUiShapes() : iClock(0), iInk(NULL), iInkCol(0) {}
    ~CUiShapes();
    // a disc of diameter aD in an aD x aD mask; aRingW > 0: only a ring that wide;
    // aRingW < 0: the outside of the disc (to cut round corners into a picture)
    CFbsBitmap* Disc(TInt aD, TInt aRingW = 0);
    // an icon of size aS drawn white on black at 4 x and reduced; the mask is Box(aS) square,
    // the icon's centre in its middle
    CFbsBitmap* IconMask(TInt aIcon, TInt aS, class CUiFonts& aFonts);
    static TInt Box(TInt aS) { return (aS * 3 / 2 + 3) & ~1; }
    // paint aCol through aMask's aSrc rectangle at aAt
    void Fill(CFbsBitGc& aGc, const TPoint& aAt, CFbsBitmap* aMask, const TRect& aSrc, TUint32 aCol);
    // anti-aliased rounded rectangle and disc (corners from Disc masks)
    void RRect(CFbsBitGc& aGc, TInt x1, TInt y1, TInt x2, TInt y2, TInt r, TUint32 aCol);
private:
    struct TEntry { TInt iKind; TInt iA; TInt iB; CFbsBitmap* iMask; TUint32 iUse; };
    CFbsBitmap* Find(TInt aKind, TInt aA, TInt aB);
    CFbsBitmap* Keep(TInt aKind, TInt aA, TInt aB, CFbsBitmap* aMask);   // NULL: not kept (deleted)
    CFbsBitmap* MakeDiscL(TInt aD, TInt aRingW);
    CFbsBitmap* MakeIconL(TInt aIcon, TInt aS, CUiFonts& aFonts);
    enum { KMaxEntries = 160 };
    RArray<TEntry> iCache;
    TUint32 iClock;
    CUiCanvas* iInk;            // a solid colour to blit through the masks
    TUint32 iInkCol;
    };

// Fonts by (pixel size, bold), fetched once from a bitmap device.
class CUiFonts : public CBase
    {
public:
    static CUiFonts* NewL(CFbsBitmapDevice* aDevice);
    ~CUiFonts();
    CFont* Font(TInt aPx, TBool aBold);
    CUiShapes& Shapes() { return iShapes; }
private:
    CUiShapes iShapes;
    enum { KMax = 24 };
    CFbsBitmapDevice* iDev;     // not owned (must outlive fonts)
    TFontSpec iBase;
    TInt iCount;
    TInt iPx[KMax];
    TBool iBold[KMax];
    CFont* iFont[KMax];
    };

class TUiPainter
    {
public:
    TUiPainter(CFbsBitGc& aGc, CUiFonts& aFonts, TInt aW);
    TInt U(TInt v) const { return v * iW / 360; }
    void Rect(TInt x1, TInt y1, TInt x2, TInt y2, TUint32 aCol);
    void RRect(TInt x1, TInt y1, TInt x2, TInt y2, TInt r, TUint32 aCol);
    void Frame(TInt x1, TInt y1, TInt x2, TInt y2, TUint32 aCol);
    void Circle(TInt cx, TInt cy, TInt r, TUint32 aCol);
    void Ring(TInt cx, TInt cy, TInt r, TUint32 aCol, TInt aW);
    void Poly(const TPoint* aPts, TInt aN, TUint32 aCol);
    void Lines(const TPoint* aPts, TInt aN, TUint32 aCol, TInt aW);
    void Text(TInt x, TInt y, const TDesC& aText, TUint32 aCol, TInt aSize, TBool aBold = EFalse);
    // text cut to maxw with ".." (pys60 fit)
    void TextFit(TInt x, TInt y, const TDesC& aText, TUint32 aCol, TInt aSize, TInt aMaxW, TBool aBold = EFalse);
    void TextCentre(TInt cx, TInt y, const TDesC& aText, TUint32 aCol, TInt aSize, TBool aBold = EFalse);
    TInt Width(const TDesC& aText, TInt aSize, TBool aBold = EFalse);
    void Fit(const TDesC& aText, TInt aSize, TInt aMaxW, TBool aBold, TDes& aOut);
    // word wrap; draws when aDraw; returns the lines used
    TInt Wrap(const TDesC& aText, TInt x, TInt y, TInt aMaxW, TInt aSize, TUint32 aCol,
              TInt aMaxLines, TBool aBold, TInt aStep, TBool aDraw);
    void Icon(TInt aIcon, TInt cx, TInt cy, TInt s, TUint32 aCol);
    void Image(const CFbsBitmap* aBmp, TInt x, TInt y) { iGc.BitBlt(TPoint(x, y), aBmp); }
    CFbsBitGc& Gc() { return iGc; }
    // raw: plain stair-step drawing (used to make the smooth masks themselves)
    void SetRaw(TBool aRaw) { iRaw = aRaw; }
    void IconRaw(TInt aIcon, TInt cx, TInt cy, TInt s, TUint32 aCol);
private:
    void IconPoly(const TInt* aPm, TInt aN, TInt cx, TInt cy, TInt h, TUint32 aCol, TInt aDir);
    void IconLines(const TInt* aPm, TInt aN, TInt cx, TInt cy, TInt h, TUint32 aCol, TInt aW, TInt aDir);
    void IconRect(TInt x1, TInt y1, TInt x2, TInt y2, TInt cx, TInt cy, TInt h, TUint32 aCol);
    CFbsBitGc& iGc;
    CUiFonts& iFonts;
    TInt iW;
    TBool iRaw;
    };

// An offscreen bitmap with its device and gc.
class CUiCanvas : public CBase
    {
public:
    // aWs: a CWsBitmap (window server knows it: cheapest blit to a window)
    static CUiCanvas* NewL(const TSize& aSize, TDisplayMode aMode, TBool aWs = EFalse);
    ~CUiCanvas();
    CFbsBitmap* Bitmap() { return iBmp; }
    CFbsBitmapDevice* Device() { return iDev; }
    CFbsBitGc& Gc() { return *iGc; }
    TSize Size() const { return iBmp->SizeInPixels(); }
private:
    CFbsBitmap* iBmp;
    CFbsBitmapDevice* iDev;
    CFbsBitGc* iGc;
    };

// UTF-8 -> UTF-16 into a new HBufC (NULL-safe: empty text for NULL)
HBufC* UiFromUtf8L(const char* aUtf8);
HBufC* UiFromUtf8L(const TDesC8& aUtf8);
// "m:ss"
void UiFmtTime(TInt aSecs, TDes& aOut);
#endif
