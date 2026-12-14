// ui_gfx: see ui_gfx.h
#include <coemain.h>
#include <w32std.h>
#include <utf.h>
#include "ui_gfx.h"

TUint32 UiBlend(TUint32 c1, TUint32 c2, TInt a)
    {
    TUint32 out = 0;
    for (TInt sh = 16; sh >= 0; sh -= 8)
        {
        TInt x = (c1 >> sh) & 255;
        TInt y = (c2 >> sh) & 255;
        TInt v = x + ((y - x) * a + (y >= x ? 500 : -500)) / 1000;
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        out |= ((TUint32)v) << sh;
        }
    return out;
    }

TUint32 UiScale(TUint32 c, TInt f)
    {
    TUint32 out = 0;
    for (TInt sh = 16; sh >= 0; sh -= 8)
        {
        TInt v = (TInt)((c >> sh) & 255) * f / 1000;
        if (v > 255) v = 255;
        out |= ((TUint32)v) << sh;
        }
    return out;
    }

// ------------------------------------------------------------------ fonts
CUiFonts* CUiFonts::NewL(CFbsBitmapDevice* aDevice)
    {
    CUiFonts* self = new (ELeave) CUiFonts;
    self->iDev = aDevice;
    self->iBase = CCoeEnv::Static()->NormalFont()->FontSpecInTwips();
    self->iBase.iFontStyle.SetBitmapType(EAntiAliasedGlyphBitmap);
    return self;
    }

CUiFonts::~CUiFonts()
    {
    for (TInt i = 0; i < iCount; i++)
        iDev->ReleaseFont(iFont[i]);
    }

CFont* CUiFonts::Font(TInt aPx, TBool aBold)
    {
    aBold = aBold ? 1 : 0;
    for (TInt i = 0; i < iCount; i++)
        if (iPx[i] == aPx && iBold[i] == aBold)
            return iFont[i];
    TFontSpec spec = iBase;
    spec.iHeight = aPx;
    spec.iFontStyle.SetStrokeWeight(aBold ? EStrokeWeightBold : EStrokeWeightNormal);
    CFont* f = NULL;
    if (iDev->GetNearestFontToDesignHeightInPixels(f, spec) != KErrNone || !f)
        return const_cast<CFont*>(CCoeEnv::Static()->NormalFont());   // never released (not in the table)
    if (iCount == KMax)
        {
        // table full: drop the oldest
        iDev->ReleaseFont(iFont[0]);
        for (TInt k = 1; k < KMax; k++)
            { iPx[k - 1] = iPx[k]; iBold[k - 1] = iBold[k]; iFont[k - 1] = iFont[k]; }
        iCount--;
        }
    iPx[iCount] = aPx;
    iBold[iCount] = aBold;
    iFont[iCount] = f;
    iCount++;
    return f;
    }

// ------------------------------------------------------------------ painter
TUiPainter::TUiPainter(CFbsBitGc& aGc, CUiFonts& aFonts, TInt aW)
    : iGc(aGc), iFonts(aFonts), iW(aW)
    {
    }

void TUiPainter::Rect(TInt x1, TInt y1, TInt x2, TInt y2, TUint32 aCol)
    {
    if (x2 <= x1 || y2 <= y1) return;
    iGc.SetPenStyle(CGraphicsContext::ENullPen);
    iGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    iGc.SetBrushColor(UiRgb(aCol));
    iGc.DrawRect(TRect(x1, y1, x2, y2));
    }

void TUiPainter::RRect(TInt x1, TInt y1, TInt x2, TInt y2, TInt r, TUint32 aCol)
    {
    TInt m = Min((x2 - x1) / 2, (y2 - y1) / 2);
    if (r > m) r = m;
    if (r < 2) { Rect(x1, y1, x2, y2, aCol); return; }
    iGc.SetPenStyle(CGraphicsContext::ESolidPen);
    iGc.SetPenSize(TSize(1, 1));
    iGc.SetPenColor(UiRgb(aCol));
    iGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    iGc.SetBrushColor(UiRgb(aCol));
    iGc.DrawRoundRect(TRect(x1, y1, x2, y2), TSize(r, r));
    }

void TUiPainter::Frame(TInt x1, TInt y1, TInt x2, TInt y2, TUint32 aCol)
    {
    iGc.SetPenStyle(CGraphicsContext::ESolidPen);
    iGc.SetPenSize(TSize(1, 1));
    iGc.SetPenColor(UiRgb(aCol));
    iGc.SetBrushStyle(CGraphicsContext::ENullBrush);
    iGc.DrawRect(TRect(x1, y1, x2, y2));
    }

void TUiPainter::Circle(TInt cx, TInt cy, TInt r, TUint32 aCol)
    {
    if (r < 1) r = 1;
    iGc.SetPenStyle(CGraphicsContext::ESolidPen);
    iGc.SetPenSize(TSize(1, 1));
    iGc.SetPenColor(UiRgb(aCol));
    iGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    iGc.SetBrushColor(UiRgb(aCol));
    iGc.DrawEllipse(TRect(cx - r, cy - r, cx + r + 1, cy + r + 1));
    }

void TUiPainter::Ring(TInt cx, TInt cy, TInt r, TUint32 aCol, TInt aW)
    {
    iGc.SetPenStyle(CGraphicsContext::ESolidPen);
    iGc.SetPenSize(TSize(aW, aW));
    iGc.SetPenColor(UiRgb(aCol));
    iGc.SetBrushStyle(CGraphicsContext::ENullBrush);
    iGc.DrawEllipse(TRect(cx - r, cy - r, cx + r + 1, cy + r + 1));
    iGc.SetPenSize(TSize(1, 1));
    }

void TUiPainter::Poly(const TPoint* aPts, TInt aN, TUint32 aCol)
    {
    iGc.SetPenStyle(CGraphicsContext::ESolidPen);
    iGc.SetPenSize(TSize(1, 1));
    iGc.SetPenColor(UiRgb(aCol));
    iGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    iGc.SetBrushColor(UiRgb(aCol));
    iGc.DrawPolygon(aPts, aN, CGraphicsContext::EWinding);
    }

void TUiPainter::Lines(const TPoint* aPts, TInt aN, TUint32 aCol, TInt aW)
    {
    iGc.SetPenStyle(CGraphicsContext::ESolidPen);
    iGc.SetPenSize(TSize(aW, aW));
    iGc.SetPenColor(UiRgb(aCol));
    iGc.SetBrushStyle(CGraphicsContext::ENullBrush);
    iGc.DrawPolyLine(aPts, aN);
    iGc.SetPenSize(TSize(1, 1));
    }

TInt TUiPainter::Width(const TDesC& aText, TInt aSize, TBool aBold)
    {
    return iFonts.Font(aSize, aBold)->TextWidthInPixels(aText);
    }

void TUiPainter::Text(TInt x, TInt y, const TDesC& aText, TUint32 aCol, TInt aSize, TBool aBold)
    {
    if (aText.Length() == 0) return;
    CFont* f = iFonts.Font(aSize, aBold);
    iGc.UseFont(f);
    iGc.SetPenStyle(CGraphicsContext::ESolidPen);
    iGc.SetPenColor(UiRgb(aCol));
    iGc.SetBrushStyle(CGraphicsContext::ENullBrush);
    // the python painter puts the baseline at y + 0.82*size
    iGc.DrawText(aText, TPoint(x, y + (aSize * 82) / 100));
    iGc.DiscardFont();
    }

void TUiPainter::Fit(const TDesC& aText, TInt aSize, TInt aMaxW, TBool aBold, TDes& aOut)
    {
    aOut.Zero();
    if (aMaxW <= 0) return;
    CFont* f = iFonts.Font(aSize, aBold);
    TPtrC t = aText.Left(aOut.MaxLength());
    if (f->TextWidthInPixels(t) <= aMaxW && t.Length() == aText.Length())
        { aOut.Copy(t); return; }
    _LIT(KDots, "..");
    TInt n = f->TextCount(t, aMaxW - f->TextWidthInPixels(KDots));
    if (n > aOut.MaxLength() - 2) n = aOut.MaxLength() - 2;
    if (n < 0) n = 0;
    aOut.Copy(t.Left(n));
    aOut.TrimRight();
    aOut.Append(KDots);
    }

void TUiPainter::TextFit(TInt x, TInt y, const TDesC& aText, TUint32 aCol, TInt aSize, TInt aMaxW, TBool aBold)
    {
    TBuf<160> b;
    Fit(aText, aSize, aMaxW, aBold, b);
    Text(x, y, b, aCol, aSize, aBold);
    }

void TUiPainter::TextCentre(TInt cx, TInt y, const TDesC& aText, TUint32 aCol, TInt aSize, TBool aBold)
    {
    Text(cx - Width(aText, aSize, aBold) / 2, y, aText, aCol, aSize, aBold);
    }

TInt TUiPainter::Wrap(const TDesC& aText, TInt x, TInt y, TInt aMaxW, TInt aSize, TUint32 aCol,
                      TInt aMaxLines, TBool aBold, TInt aStep, TBool aDraw)
    {
    CFont* f = iFonts.Font(aSize, aBold);
    if (aStep <= 0) aStep = aSize * 135 / 100;
    TInt n = 0;
    TInt pos = 0;
    TInt len = aText.Length();
    while (pos < len && n < aMaxLines)
        {
        while (pos < len && aText[pos] == ' ') pos++;
        if (pos >= len) break;
        TPtrC rest = aText.Mid(pos);
        TInt fit = f->TextCount(rest, aMaxW);
        if (fit <= 0) fit = 1;
        TInt take = fit;
        if (fit < rest.Length())
            {
            // break at the last space that fits
            TInt sp = fit;
            while (sp > 0 && rest[sp] != ' ') sp--;
            if (sp > 0) take = sp;
            }
        TPtrC line = rest.Left(take);
        if (aDraw)
            {
            if (n == aMaxLines - 1 && pos + take < len)
                TextFit(x, y, rest, aCol, aSize, aMaxW, aBold);
            else
                Text(x, y, line, aCol, aSize, aBold);
            }
        pos += take;
        y += aStep;
        n++;
        }
    return n;
    }

// ------------------------------------------------------------------ icons
// Icon shapes in 1/1000 of the half size h, as in pys60/ui.py icon().
void TUiPainter::IconPoly(const TInt* aPm, TInt aN, TInt cx, TInt cy, TInt h, TUint32 aCol, TInt aDir)
    {
    TPoint pts[12];
    for (TInt i = 0; i < aN && i < 12; i++)
        pts[i] = TPoint(cx + aPm[2 * i] * h / 1000, cy + aDir * aPm[2 * i + 1] * h / 1000);
    Poly(pts, aN, aCol);
    }

void TUiPainter::IconLines(const TInt* aPm, TInt aN, TInt cx, TInt cy, TInt h, TUint32 aCol, TInt aW, TInt aDir)
    {
    TPoint pts[12];
    for (TInt i = 0; i < aN && i < 12; i++)
        pts[i] = TPoint(cx + aPm[2 * i] * h / 1000, cy + aDir * aPm[2 * i + 1] * h / 1000);
    Lines(pts, aN, aCol, aW);
    }

void TUiPainter::IconRect(TInt x1, TInt y1, TInt x2, TInt y2, TInt cx, TInt cy, TInt h, TUint32 aCol)
    {
    Rect(cx + x1 * h / 1000, cy + y1 * h / 1000, cx + x2 * h / 1000, cy + y2 * h / 1000, aCol);
    }

void TUiPainter::Icon(TInt aIcon, TInt cx, TInt cy, TInt s, TUint32 aCol)
    {
    TInt h = s / 2;
    if (h < 1) h = 1;
    TInt w9 = Max(2, s / 9), w10 = Max(2, s / 10), w11 = Max(2, s / 11), w12 = Max(2, s / 12);
    switch (aIcon)
        {
    case EIcPlay:
        { static const TInt p[] = {-600, -800, 850, 0, -600, 800}; IconPoly(p, 3, cx, cy, h, aCol, 1); break; }
    case EIcPause:
        {
        TInt bw = s * 22 / 100;
        Rect(cx - h * 65 / 100, cy - h * 8 / 10, cx - h * 65 / 100 + bw, cy + h * 8 / 10, aCol);
        Rect(cx + h * 65 / 100 - bw, cy - h * 8 / 10, cx + h * 65 / 100, cy + h * 8 / 10, aCol);
        break;
        }
    case EIcNext:
    case EIcPrev:
        {
        TInt d = aIcon == EIcNext ? 1 : -1;
        TPoint t[3] = { TPoint(cx - d * h * 75 / 100, cy - h * 7 / 10), TPoint(cx + d * h * 4 / 10, cy),
                        TPoint(cx - d * h * 75 / 100, cy + h * 7 / 10) };
        Poly(t, 3, aCol);
        TInt bx = cx + d * h * 45 / 100;
        TInt bx2 = bx + d * s * 16 / 100;
        Rect(Min(bx, bx2), cy - h * 7 / 10, Max(bx, bx2), cy + h * 7 / 10, aCol);
        break;
        }
    case EIcSearch:
        {
        TInt r = s * 3 / 10;
        Ring(cx - s * 8 / 100, cy - s * 8 / 100, r, aCol, w10);
        TPoint l[2] = { TPoint(cx + r * 55 / 100, cy + r * 55 / 100), TPoint(cx + h * 9 / 10, cy + h * 9 / 10) };
        Lines(l, 2, aCol, Max(2, s / 8));
        break;
        }
    case EIcBack:
        {
        static const TInt a[] = {700, 0, -700, 0};
        static const TInt b[] = {-50, -650, -700, 0, -50, 650};
        IconLines(a, 2, cx, cy, h, aCol, w9, 1);
        IconLines(b, 3, cx, cy, h, aCol, w9, 1);
        break;
        }
    case EIcDown:
        { static const TInt a[] = {-700, -300, 0, 350, 700, -300}; IconLines(a, 3, cx, cy, h, aCol, w9, 1); break; }
    case EIcGear:
        Ring(cx, cy, h * 62 / 100, aCol, Max(2, s / 8));
        Circle(cx, cy, h * 2 / 10, aCol);
        Circle(cx, cy - h * 82 / 100, Max(1, h * 16 / 100), aCol);
        Circle(cx, cy + h * 82 / 100, Max(1, h * 16 / 100), aCol);
        Circle(cx - h * 82 / 100, cy, Max(1, h * 16 / 100), aCol);
        Circle(cx + h * 82 / 100, cy, Max(1, h * 16 / 100), aCol);
        break;
    case EIcPerson:
        Circle(cx, cy - h * 35 / 100, h * 38 / 100, aCol);
        RRect(cx - h * 75 / 100, cy + h * 15 / 100, cx + h * 75 / 100, cy + h * 9 / 10, h * 35 / 100, aCol);
        break;
    case EIcMore:
        for (TInt k = -1; k <= 1; k++)
            Circle(cx, cy + k * s * 3 / 10, Max(2, s * 8 / 100), aCol);
        break;
    case EIcHomeO:
        {
        static const TInt a[] = {-800, -100, 0, -800, 800, -100, 800, 800, 250, 800, 250, 250,
                                 -250, 250, -250, 800, -800, 800, -800, -100};
        IconLines(a, 10, cx, cy, h, aCol, w11, 1);
        break;
        }
    case EIcExploreO:
        {
        Ring(cx, cy, h * 82 / 100, aCol, w11);
        static const TInt a[] = {320, -320, 120, 120, -320, 320, -120, -120, 320, -320};
        IconLines(a, 5, cx, cy, h, aCol, w11, 1);
        break;
        }
    case EIcLibraryO:
        {
        static const TInt a[] = {-700, -800, -700, 800};
        static const TInt b[] = {-200, -800, -200, 800};
        static const TInt c[] = {250, -800, 800, 800};
        IconLines(a, 2, cx, cy, h, aCol, w11, 1);
        IconLines(b, 2, cx, cy, h, aCol, w11, 1);
        IconLines(c, 2, cx, cy, h, aCol, w11, 1);
        break;
        }
    case EIcLibrary:
        {
        for (TInt k = 0; k < 3; k++)
            {
            TInt x = -750 + k * 420;
            IconRect(x, -800 + (k == 2 ? 150 : 0), x + 260, 800, cx, cy, h, aCol);
            }
        static const TInt p[] = {350, -650, 600, -720, 950, 720, 700, 800};
        IconPoly(p, 4, cx, cy, h, aCol, 1);
        break;
        }
    case EIcHeart:
    case EIcHeartOn:
        {
        TInt r = s * 24 / 100;
        if (aIcon == EIcHeartOn)
            {
            Circle(cx - r * 9 / 10, cy - r * 4 / 10, r, aCol);
            Circle(cx + r * 9 / 10, cy - r * 4 / 10, r, aCol);
            TPoint t[3] = { TPoint(cx - r * 185 / 100, cy - r * 15 / 100), TPoint(cx + r * 185 / 100, cy - r * 15 / 100),
                            TPoint(cx, cy + r * 2) };
            Poly(t, 3, aCol);
            }
        else
            {
            Ring(cx - r * 9 / 10, cy - r * 4 / 10, r, aCol, w12);
            Ring(cx + r * 9 / 10, cy - r * 4 / 10, r, aCol, w12);
            TPoint t[3] = { TPoint(cx - r * 18 / 10, cy), TPoint(cx, cy + r * 2), TPoint(cx + r * 18 / 10, cy) };
            Lines(t, 3, aCol, w12);
            }
        break;
        }
    case EIcQueue:
        {
        for (TInt k = 0; k < 3; k++)
            {
            TInt y = cy - h * 6 / 10 + k * h * 55 / 100;
            Rect(cx - h * 8 / 10, y, cx + h * 3 / 10, y + Max(2, s * 9 / 100), aCol);
            }
        static const TInt p[] = {450, 50, 950, 400, 450, 750};
        IconPoly(p, 3, cx, cy, h, aCol, 1);
        break;
        }
    case EIcShuffle:
        {
        static const TInt a[] = {-800, -500, -300, -500, 300, 500, 700, 500};
        static const TInt b[] = {-800, 500, -300, 500, 300, -500, 700, -500};
        static const TInt p1[] = {600, -800, 950, -500, 600, -200};
        static const TInt p2[] = {600, 200, 950, 500, 600, 800};
        IconLines(a, 4, cx, cy, h, aCol, w10, 1);
        IconLines(b, 4, cx, cy, h, aCol, w10, 1);
        IconPoly(p1, 3, cx, cy, h, aCol, 1);
        IconPoly(p2, 3, cx, cy, h, aCol, 1);
        break;
        }
    case EIcPlus:
    case EIcMinus:
        {
        TInt w = Max(2, s * 12 / 100);
        Rect(cx - h * 75 / 100, cy - w / 2, cx + h * 75 / 100, cy + w - w / 2, aCol);
        if (aIcon == EIcPlus)
            Rect(cx - w / 2, cy - h * 75 / 100, cx + w - w / 2, cy + h * 75 / 100, aCol);
        break;
        }
    case EIcRepeat:
    case EIcRepeat1:
        {
        static const TInt a[] = {-750, 100, -750, -450, 600, -450};
        static const TInt p1[] = {450, -750, 850, -450, 450, -150};
        static const TInt b[] = {750, -100, 750, 450, -600, 450};
        static const TInt p2[] = {-450, 150, -850, 450, -450, 750};
        IconLines(a, 3, cx, cy, h, aCol, w11, 1);
        IconPoly(p1, 3, cx, cy, h, aCol, 1);
        IconLines(b, 3, cx, cy, h, aCol, w11, 1);
        IconPoly(p2, 3, cx, cy, h, aCol, 1);
        if (aIcon == EIcRepeat1)
            IconRect(-60, -300, 100, 300, cx, cy, h, aCol);
        break;
        }
    case EIcThumbUp:
    case EIcThumbUpOn:
    case EIcThumbDown:
        {
        TInt d = aIcon == EIcThumbDown ? -1 : 1;
        static const TInt hand[] = {-450, -50, -100, -850, 50, -850, 120, -700, 0, -220,
                                    700, -220, 850, -50, 650, 750, 500, 850, -450, 850, -450, -50};
        static const TInt cuff[] = {-850, -50, -550, -50, -550, 850, -850, 850, -850, -50};
        if (aIcon == EIcThumbUpOn)
            {
            IconPoly(hand, 10, cx, cy, h, aCol, d);
            IconPoly(cuff, 4, cx, cy, h, aCol, d);
            }
        else
            {
            IconLines(hand, 11, cx, cy, h, aCol, w12, d);
            IconLines(cuff, 5, cx, cy, h, aCol, w12, d);
            }
        break;
        }
    case EIcClose:
        {
        static const TInt a[] = {-600, -600, 600, 600};
        static const TInt b[] = {600, -600, -600, 600};
        IconLines(a, 2, cx, cy, h, aCol, w9, 1);
        IconLines(b, 2, cx, cy, h, aCol, w9, 1);
        break;
        }
    case EIcLogo:
        {
        // the app's red rounded screen with a white play mark (aCol unused)
        RRect(cx - h * 14 / 10, cy - h, cx + h * 14 / 10, cy + h, h * 45 / 100, KUiRed);
        static const TInt p[] = {-380, -480, 520, 0, -380, 480};
        IconPoly(p, 3, cx, cy, h, 0xFFFFFF, 1);
        break;
        }
    case EIcHomeF:
        {
        static const TInt a[] = {-800, -50, 0, -850, 800, -50, 800, 850, 250, 850, 250, 300,
                                 -250, 300, -250, 850, -800, 850};
        IconPoly(a, 9, cx, cy, h, aCol, 1);
        break;
        }
    case EIcSubs:
    case EIcSubsF:
        {
        // two lines above a screen with a play mark (filled: solid screen, dark mark)
        IconRect(-550, -900, 550, -900 + Max(80, 1000 * w11 / Max(1, h)), cx, cy, h, aCol);
        IconRect(-750, -650, 750, -650 + Max(80, 1000 * w11 / Max(1, h)), cx, cy, h, aCol);
        static const TInt fr[] = {-900, -350, 900, -350, 900, 850, -900, 850, -900, -350};
        static const TInt pl[] = {-250, -50, 350, 250, -250, 550};
        if (aIcon == EIcSubsF)
            {
            IconRect(-900, -350, 900, 851, cx, cy, h, aCol);
            IconPoly(pl, 3, cx, cy, h, 0x0F0F0F, 1);
            }
        else
            {
            IconLines(fr, 5, cx, cy, h, aCol, w11, 1);
            IconPoly(pl, 3, cx, cy, h, aCol, 1);
            }
        break;
        }
    case EIcYou:
    case EIcYouF:
        {
        // a person in a circle (the account picture)
        if (aIcon == EIcYouF) Circle(cx, cy, h * 9 / 10, aCol);
        else Ring(cx, cy, h * 9 / 10, aCol, w11);
        TUint32 c = aIcon == EIcYouF ? 0x0F0F0F : aCol;
        Circle(cx, cy - h * 22 / 100, h * 27 / 100, c);
        RRect(cx - h * 50 / 100, cy + h * 15 / 100, cx + h * 50 / 100, cy + h * 58 / 100, h * 22 / 100, c);
        break;
        }
    case EIcVideo:
        {
        // a screen with a play mark
        static const TInt a[] = {-850, -600, 850, -600, 850, 600, -850, 600, -850, -600};
        IconLines(a, 5, cx, cy, h, aCol, w10, 1);
        static const TInt p[] = {-260, -330, 360, 0, -260, 330};
        IconPoly(p, 3, cx, cy, h, aCol, 1);
        break;
        }
    case EIcDl:
        {
        static const TInt a[] = {0, -800, 0, 360};
        static const TInt b[] = {-440, -40, 0, 400, 440, -40};
        static const TInt c[] = {-560, 680, 560, 680};
        IconLines(a, 2, cx, cy, h, aCol, Max(1, s / 9), 1);
        IconLines(b, 3, cx, cy, h, aCol, Max(1, s / 9), 1);
        IconLines(c, 2, cx, cy, h, aCol, Max(1, s / 9), 1);
        break;
        }
    default:
        break;
        }
    }

// ------------------------------------------------------------------ canvas
CUiCanvas* CUiCanvas::NewL(const TSize& aSize, TDisplayMode aMode, TBool aWs)
    {
    CUiCanvas* self = new (ELeave) CUiCanvas;
    CleanupStack::PushL(self);
    if (aWs) self->iBmp = new (ELeave) CWsBitmap(CCoeEnv::Static()->WsSession());
    else self->iBmp = new (ELeave) CFbsBitmap;
    User::LeaveIfError(self->iBmp->Create(aSize, aMode));
    self->iDev = CFbsBitmapDevice::NewL(self->iBmp);
    User::LeaveIfError(self->iDev->CreateContext(self->iGc));
    CleanupStack::Pop(self);
    return self;
    }

CUiCanvas::~CUiCanvas()
    {
    delete iGc;
    delete iDev;
    delete iBmp;
    }

// ------------------------------------------------------------------ text helpers
HBufC* UiFromUtf8L(const TDesC8& aUtf8)
    {
    HBufC* b = HBufC::NewL(aUtf8.Length() + 1);
    TPtr p = b->Des();
    if (CnvUtfConverter::ConvertToUnicodeFromUtf8(p, aUtf8) < 0)
        p.Copy(aUtf8);    // not UTF-8: take the bytes as Latin-1
    // drop control characters the fonts cannot draw (pys60 clean())
    TInt j = 0;
    for (TInt i = 0; i < p.Length(); i++)
        {
        TUint c = p[i];
        if (c < 32 || (c >= 0xD800 && c <= 0xDFFF)) continue;
        p[j++] = (TUint16)c;
        }
    p.SetLength(j);
    p.Trim();
    return b;
    }

HBufC* UiFromUtf8L(const char* aUtf8)
    {
    if (!aUtf8) return HBufC::NewL(0);
    return UiFromUtf8L(TPtrC8((const TUint8*)aUtf8, User::StringLength((const TUint8*)aUtf8)));
    }

void UiFmtTime(TInt aSecs, TDes& aOut)
    {
    if (aSecs < 0) aSecs = 0;
    _LIT(KFmt, "%d:%02d");
    aOut.Format(KFmt, aSecs / 60, aSecs % 60);
    }
