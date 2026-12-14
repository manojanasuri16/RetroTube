// ui_engine: see ui_engine.h
#include <e32math.h>
#include "ui_engine.h"
#include "ui_log.h"

// ------------------------------------------------------------------ scroller
static const TReal KLnFriction = -3.2188758;   // ln(0.04): 4% of the speed left after 1 s
static const TReal KMinFling = 300.0;          // px/s to start a fling
static const TReal KStopFling = 40.0;          // px/s where it stops
static const TReal KMaxFling = 9000.0;

static TReal Exp(TReal aX)
    {
    TReal r = 0;
    Math::Exp(r, aX);
    return r;
    }

TUiScroller::TUiScroller()
    : iN(0), iPos(0), iVel(0), iMax(0), iLastC(0), iStepT(0), iFling(EFalse), iToTarget(EFalse), iTarget(0)
    {
    }

void TUiScroller::Clamp()
    {
    if (iPos > iMax) iPos = iMax;
    if (iPos < 0) iPos = 0;
    }

void TUiScroller::SetMax(TInt aMax)
    {
    iMax = aMax < 0 ? 0 : aMax;
    Clamp();
    }

void TUiScroller::SetPos(TInt aPos)
    {
    iPos = aPos;
    Clamp();
    }

TBool TUiScroller::Down(TInt64 aT, TInt aC)
    {
    TBool fast = iFling && (iVel > 150 || iVel < -150);
    iFling = EFalse;
    iToTarget = EFalse;
    iN = 0;
    iLastC = aC;
    iT[0] = aT;
    iC[0] = aC;
    iN = 1;
    return fast;
    }

void TUiScroller::Drag(TInt64 aT, TInt aC)
    {
    iPos -= (aC - iLastC);
    iLastC = aC;
    Clamp();
    if (iN == KTrail)
        {
        for (TInt i = 1; i < KTrail; i++) { iT[i - 1] = iT[i]; iC[i - 1] = iC[i]; }
        iN--;
        }
    iT[iN] = aT;
    iC[iN] = aC;
    iN++;
    }

void TUiScroller::Up(TInt64 aT, TInt aC)
    {
    // finger speed over the last ~100 ms
    TInt first = -1;
    for (TInt i = 0; i < iN; i++)
        if (aT - iT[i] <= 100000) { first = i; break; }
    if (first < 0) return;
    TInt64 dtUs = aT - iT[first];
    if (dtUs < 10000) return;
    TReal v = (TReal)(aC - iC[first]) * 1000000.0 / (TReal)dtUs;
    if (v > KMaxFling) v = KMaxFling;
    if (v < -KMaxFling) v = -KMaxFling;
    if (v > KMinFling || v < -KMinFling)
        {
        iVel = -v;
        iFling = ETrue;
        iStepT = aT;
        }
    }

void TUiScroller::AnimateTo(TInt aPos, TInt64 aT)
    {
    if (aPos < 0) aPos = 0;
    if (aPos > iMax) aPos = iMax;
    if (aPos == (TInt)iPos && !iFling) return;
    iTarget = aPos;
    iToTarget = ETrue;
    iFling = EFalse;
    iStepT = aT;
    }

TBool TUiScroller::Step(TInt64 aT)
    {
    if (!iFling && !iToTarget) return EFalse;
    TReal dt = (TReal)(aT - iStepT) / 1000000.0;
    iStepT = aT;
    if (dt < 0) dt = 0;
    if (dt > 0.1) dt = 0.1;
    if (iToTarget)
        {
        if (iTarget > iMax) iTarget = iMax;     // the content got shorter meanwhile
        if (iTarget < 0) iTarget = 0;
        TReal d = iTarget - iPos;
        iPos += d * (1.0 - Exp(-dt * 10.0));
        if (d < 0.75 && d > -0.75) { iPos = iTarget; iToTarget = EFalse; }
        Clamp();
        return ETrue;
        }
    TReal old = iPos;
    iPos += iVel * dt;
    Clamp();
    iVel *= Exp(KLnFriction * dt);
    if (iPos == old || (iVel < KStopFling && iVel > -KStopFling))
        iFling = EFalse;
    return ETrue;
    }

// ------------------------------------------------------------------ tiles
CUiTiles* CUiTiles::NewL(TInt aW, TInt aTileH, TInt aSlots, TDisplayMode aMode,
                         CUiFonts& aFonts, MUiContent& aContent)
    {
    CUiTiles* self = new (ELeave) CUiTiles(aFonts, aContent);
    CleanupStack::PushL(self);
    self->iW = aW;
    self->iTileH = aTileH;
    self->iBg = KUiBg;
    self->iFetchFirst = 0;
    self->iFetchLast = 2;
    self->iKeepFirst = 0;
    self->iKeepLast = aSlots - 1;
    self->iLastScroll = -1;
    for (TInt i = 0; i < aSlots; i++)
        {
        TSlot s;
        s.iTile = -1;
        s.iValid = EFalse;
        s.iMissing = EFalse;
        s.iUse = 0;
        s.iCanvas = NULL;
        // canvases are made on first use (a short page needs few)
        self->iSlots.AppendL(s);
        }
    self->iSlots[0].iCanvas = CUiCanvas::NewL(TSize(aW, aTileH), aMode);
    CleanupStack::Pop(self);
    return self;
    }

CUiTiles::~CUiTiles()
    {
    for (TInt i = 0; i < iSlots.Count(); i++)
        delete iSlots[i].iCanvas;
    iSlots.Close();
    }

void CUiTiles::InvalidateAll()
    {
    iIdleRuns = 0;
    iGaveUp = EFalse;
    for (TInt i = 0; i < iSlots.Count(); i++)
        iSlots[i].iValid = EFalse;
    }

void CUiTiles::Invalidate(TInt aY0, TInt aY1)
    {
    for (TInt i = 0; i < iSlots.Count(); i++)
        {
        TInt t0 = iSlots[i].iTile * iTileH;
        if (iSlots[i].iValid && t0 < aY1 && t0 + iTileH > aY0)
            {
            iSlots[i].iValid = EFalse;
            iIdleRuns = 0;
            iGaveUp = EFalse;
            }
        }
    }

void CUiTiles::Window(TInt aScroll, TInt aViewH)
    {
    TInt first = aScroll / iTileH;
    TInt last = (aScroll + aViewH - 1) / iTileH;
    TInt screen = (aViewH + iTileH - 1) / iTileH;
    iFetchFirst = first - 1;
    iFetchLast = last + screen;
    // keep at most the slots: two thirds of the spare ones below the view, the rest above
    TInt budget = iSlots.Count() - (last - first + 1);
    if (budget < 0) budget = 0;
    TInt below = budget * 2 / 3;
    if (below < screen && budget >= screen) below = screen;
    if (below > budget) below = budget;
    TInt above = budget - below;
    iKeepFirst = first - above;
    iKeepLast = last + below;
    if (aScroll != iLastScroll)
        {
        iLastScroll = aScroll;
        iIdleRuns = 0;
        iGaveUp = EFalse;
        }
    }

// tile there, valid and (when aNeedThumbs) painted with its thumbnails asked for
TBool CUiTiles::Present(TInt aTile, TBool aNeedThumbs)
    {
    for (TInt i = 0; i < iSlots.Count(); i++)
        {
        const TSlot& s = iSlots[i];
        if (s.iTile == aTile && s.iCanvas)
            return s.iValid && !(aNeedThumbs && s.iMissing);
        }
    return EFalse;
    }

void CUiTiles::RenderTile(TSlot& aSlot, TInt aTile)
    {
    CFbsBitGc& gc = aSlot.iCanvas->Gc();
    gc.Reset();
    gc.SetOrigin(TPoint(0, 0));
    TUiPainter p(gc, iFonts, iW);
    p.Rect(0, 0, iW, iTileH, iBg);
    gc.SetOrigin(TPoint(0, -aTile * iTileH));
    iContent.TileBegin(aTile >= iFetchFirst && aTile <= iFetchLast);
    iContent.PaintContent(p, aTile * iTileH, (aTile + 1) * iTileH);
    aSlot.iMissing = iContent.TileEnd();
    gc.SetOrigin(TPoint(0, 0));
    aSlot.iTile = aTile;
    aSlot.iValid = ETrue;
    iRendered++;
    }

TInt CUiTiles::SlotFor(TInt aTile, TBool aRender)
    {
    TInt free = -1;
    for (TInt i = 0; i < iSlots.Count(); i++)
        {
        TSlot& s = iSlots[i];
        if (s.iTile == aTile && s.iCanvas)
            {
            TBool stale = s.iMissing && aTile >= iFetchFirst && aTile <= iFetchLast;
            if (!s.iValid || (stale && aRender))
                {
                if (!aRender) return -1;
                RenderTile(s, aTile);
                }
            s.iUse = ++iClock;
            return i;
            }
        // least recently used, but first a slot that is empty or holds a tile nobody wants now
        TUint32 use = (!s.iCanvas || s.iTile < iKeepFirst || s.iTile > iKeepLast) ? 0 : s.iUse;
        TUint32 fuse = free < 0 ? 0 : ((!iSlots[free].iCanvas || iSlots[free].iTile < iKeepFirst ||
                                       iSlots[free].iTile > iKeepLast) ? 0 : iSlots[free].iUse);
        if (free < 0 || fuse > use) free = i;
        }
    if (!aRender) return -1;
    TSlot& s = iSlots[free];
    if (!s.iCanvas)
        {
        TRAPD(err, s.iCanvas = CUiCanvas::NewL(TSize(iW, iTileH), iSlots[0].iCanvas->Bitmap()->DisplayMode()));
        if (err != KErrNone)
            {
            UiLog(_L("tiles: no memory for a tile (%d)"), err);
            // reuse the oldest slot that has a canvas
            free = -1;
            for (TInt i = 0; i < iSlots.Count(); i++)
                if (iSlots[i].iCanvas && (free < 0 || iSlots[free].iUse > iSlots[i].iUse)) free = i;
            if (free < 0) return -1;
            }
        }
    TSlot& t = iSlots[free];
    RenderTile(t, aTile);
    t.iUse = ++iClock;
    return free;
    }

void CUiTiles::Blit(CFbsBitGc& aDst, TInt aScroll, const TRect& aView)
    {
    TInt viewH = aView.Height();
    Window(aScroll, viewH);
    TInt first = aScroll / iTileH;
    TInt last = (aScroll + viewH - 1) / iTileH;
    for (TInt t = first; t <= last; t++)
        {
        TInt slot = SlotFor(t, ETrue);
        TInt ty = aView.iTl.iY + t * iTileH - aScroll;    // screen y of the tile top
        TInt sy0 = 0;
        TInt sy1 = iTileH;
        if (ty < aView.iTl.iY) sy0 = aView.iTl.iY - ty;
        if (ty + iTileH > aView.iBr.iY) sy1 = aView.iBr.iY - ty;
        if (sy1 <= sy0) continue;
        if (slot < 0)
            {
            aDst.SetPenStyle(CGraphicsContext::ENullPen);
            aDst.SetBrushStyle(CGraphicsContext::ESolidBrush);
            aDst.SetBrushColor(UiRgb(iBg));
            aDst.DrawRect(TRect(aView.iTl.iX, ty + sy0, aView.iTl.iX + iW, ty + sy1));
            continue;
            }
        aDst.BitBlt(TPoint(aView.iTl.iX, ty + sy0), iSlots[slot].iCanvas->Bitmap(),
                    TRect(0, sy0, iW, sy1));
        }
    }

TBool CUiTiles::Prerender(TInt aScroll, TInt aViewH, TInt aTotal)
    {
    // one tile per call: first the view and the next screen (with thumbnails), then the
    // rest of the keep range (without). The keep range never holds more tiles than there are
    // slots, so this always ends (0.2.1 let the two ends evict each other forever).
    Window(aScroll, aViewH);
    if (iGaveUp) return EFalse;
    if (++iIdleRuns > 4 * iSlots.Count())
        {
        iGaveUp = ETrue;
        UiLog(_L("tiles: prerender stopped after %d tiles (scroll %d)"), iIdleRuns - 1, aScroll);
        return EFalse;
        }
    TInt first = aScroll / iTileH;
    TInt last = (aScroll + aViewH - 1) / iTileH;
    TInt maxTile = aTotal > 0 ? (aTotal - 1) / iTileH : 0;
    TInt span = Max(iKeepLast - last, first - iKeepFirst);
    for (TInt pass = 0; pass < 2; pass++)
        {
        TInt lo = pass == 0 ? Max(iFetchFirst, iKeepFirst) : iKeepFirst;
        TInt hi = pass == 0 ? Min(iFetchLast, iKeepLast) : iKeepLast;
        for (TInt t = first; t <= last; t++)
            if (t <= maxTile && !Present(t, ETrue)) { SlotFor(t, ETrue); return ETrue; }
        for (TInt d = 1; d <= span; d++)
            {
            TInt cand[2];
            cand[0] = last + d;
            cand[1] = first - d;
            for (TInt k = 0; k < 2; k++)
                {
                TInt t = cand[k];
                if (t < 0 || t > maxTile || t < lo || t > hi) continue;
                TBool needThumbs = t >= iFetchFirst && t <= iFetchLast;
                if (Present(t, needThumbs)) continue;
                SlotFor(t, ETrue);
                return ETrue;
                }
            }
        }
    iIdleRuns = 0;
    return EFalse;
    }

// ------------------------------------------------------------------ strip
void CUiStrip::Prepare(TDisplayMode aMode, CUiFonts& aFonts, MUiStripContent& aSrc, TInt aScreenW, TUint32 aBg)
    {
    if (!iCanvas)
        {
        TInt w = iW < aScreenW ? aScreenW : iW;
        TRAPD(err, iCanvas = CUiCanvas::NewL(TSize(w, iH), aMode));
        if (err != KErrNone) { UiLog(_L("strip: no memory (%d)"), err); return; }
        iDirty = ETrue;
        }
    if (!iDirty) return;
    CFbsBitGc& gc = iCanvas->Gc();
    gc.Reset();
    TUiPainter p(gc, aFonts, aScreenW);
    TSize s = iCanvas->Size();
    p.Rect(0, 0, s.iWidth, s.iHeight, aBg);
    aSrc.PaintStrip(p, iId, s.iWidth, iH);
    iDirty = EFalse;
    }

void CUiStrip::Blit(CFbsBitGc& aDst, TInt aX, TInt aY, TInt aViewW)
    {
    if (!iCanvas) return;
    TInt sx = iScroll.Pos();
    aDst.BitBlt(TPoint(aX, aY), iCanvas->Bitmap(), TRect(sx, 0, sx + aViewW, iH));
    }

// ------------------------------------------------------------------ frame timer
CUiFrameTimer* CUiFrameTimer::NewL(MUiFrameClient& aClient, TInt aPeriodUs)
    {
    CUiFrameTimer* self = new (ELeave) CUiFrameTimer(aClient, aPeriodUs);
    CleanupStack::PushL(self);
    User::LeaveIfError(self->iTimer.CreateLocal());
    CleanupStack::Pop(self);
    return self;
    }

CUiFrameTimer::CUiFrameTimer(MUiFrameClient& aClient, TInt aPeriodUs)
    : CActive(EPriorityHigh), iClient(aClient), iPeriod(aPeriodUs)
    {
    CActiveScheduler::Add(this);
    }

CUiFrameTimer::~CUiFrameTimer()
    {
    Cancel();
    iTimer.Close();
    }

void CUiFrameTimer::Start()
    {
    if (iRunning) return;
    iRunning = ETrue;
    iNext = UiNowUs() + iPeriod;
    Schedule();
    }

void CUiFrameTimer::Stop()
    {
    iRunning = EFalse;
    Cancel();
    }

void CUiFrameTimer::Schedule()
    {
    if (IsActive()) return;
    TInt64 now = UiNowUs();
    if (iNext < now - iPeriod) iNext = now;          // fell behind: do not try to catch up
    TInt64 wait = iNext - now;
    if (wait < 1000) wait = 1000;
    iTimer.HighRes(iStatus, TTimeIntervalMicroSeconds32((TInt)wait));
    SetActive();
    }

void CUiFrameTimer::RunL()
    {
    if (!iRunning) return;
    iNext += iPeriod;
    iClient.Frame();         // may call Stop()
    if (iRunning) Schedule();
    }

void CUiFrameTimer::DoCancel()
    {
    iTimer.Cancel();
    }
