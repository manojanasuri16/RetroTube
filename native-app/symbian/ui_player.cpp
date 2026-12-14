// ui_player: see ui_player.h. Geometry from pys60/ui.py draw_player / draw_now_tab.
#include <e32keys.h>
#include "ui_player.h"
#include "ui_view.h"
#include "ui_log.h"

const TInt KPlTileH = 256;
const TInt KPlSlots = 6;

enum { ERowHead = 0, ERowItem, ERowLyric, ERowTitle, ERowMsg };

CUiPlayer* CUiPlayer::NewL(CUiView& aView)
    {
    CUiPlayer* self = new (ELeave) CUiPlayer(aView);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
    }

void CUiPlayer::ConstructL()
    {
    iTint = KUiTint;
    iStaticDirty = ETrue;
    iLyrAuto = ETrue;
    iCurLine = -1;
    iTopH = iView.U(112);
    iBottomY = iView.H() - iView.U(52) - iView.U(108);
    iStatic = CUiCanvas::NewL(TSize(iView.W(), iView.H()), iView.Mode());
    iTiles = CUiTiles::NewL(iView.W(), KPlTileH, KPlSlots, iView.Mode(), iView.Fonts(), *this);
    }

CUiPlayer::~CUiPlayer()
    {
    delete iStatic;
    delete iTiles;
    iRowY.Close();
    iRowH.Close();
    iRowKind.Close();
    iRowItem.Close();
    iRowArg.Close();
    }

// pys60 grad_color: art colour at the top to near black at the bottom
TUint32 CUiPlayer::Grad(TInt y) const
    {
    TInt h = iView.H();
    TInt f = (TInt)((TInt64)y * 1000 / h);
    if (f < 550)
        return UiBlend(iTint, UiScale(iTint, 480), f * 1000 / 550);
    return UiBlend(UiScale(iTint, 480), UiScale(iTint, 140), (f - 550) * 1000 / 450);
    }

void CUiPlayer::UpdateTint()
    {
    const CUiItem* it = iView.Model().Current();
    TUint32 c = KUiTint;
    if (it && it->iThumb->Length())
        {
        TUint32 col;
        if (iView.Thumbs().Color(*it->iThumb, col)) c = col;
        }
    if (c != iTint)
        {
        iTint = c;
        iStaticDirty = ETrue;
        }
    iTiles->SetBg(Grad((iTopH + iBottomY) / 2));
    }

void CUiPlayer::SetTab(TInt aTab)
    {
    if (aTab == iTab) aTab = ENowPlayer;      // tapping the open tab closes it
    iTab = aTab;
    iLyrAuto = ETrue;
    iScroll.Stop();
    iScroll.SetPos(0);
    if (iTab == ENowRelated)
        {
        const CUiItem* cur = iView.Model().Current();
        iView.Model().Request(EFeedRelated, cur, KNullDesC, 0);
        }
    BuildList();
    if (iTab == ENowLyrics) FollowLyrics(EFalse);
    iStaticDirty = ETrue;
    iView.Redraw();
    }

// ------------------------------------------------------------------ list
void CUiPlayer::BuildList()
    {
    iRowY.Reset(); iRowH.Reset(); iRowKind.Reset(); iRowItem.Reset(); iRowArg.Reset();
    iTotal = 0;
    MUiModel& m = iView.Model();
    TInt u = iView.U(1);
    // one row: (kind, height, item, arg)
#define ROW(k, h, it, a) { iRowY.Append(iTotal); iRowH.Append(h); iRowKind.Append(k); \
                           iRowItem.Append((CUiItem*)(it)); iRowArg.Append(a); iTotal += (h); }
    if (iTab == ENowQueue)
        {
        const RPointerArray<CUiItem>* q = NULL;
        m.Queue(q);
        ROW(ERowHead, 36 * u, NULL, 0);
        if (q)
            for (TInt i = 0; i < q->Count(); i++)
                ROW(ERowItem, 60 * u, (*q)[i], i);
        }
    else if (iTab == ENowLyrics)
        {
        const CUiLyrics* l = NULL;
        TInt st = m.Lyrics(l);
        if (st != ELoadOk || !l || l->iLines.Count() == 0)
            ROW(ERowMsg, 60 * u, NULL, st)
        else
            {
            TInt size = iView.U(22);
            TInt step = size * 13 / 10;
            TUiPainter p(iStatic->Gc(), iView.Fonts(), iView.W());
            TInt pad = iView.U(8);
            iTotal = pad;
            for (TInt i = 0; i < l->iLines.Count(); i++)
                {
                TInt n = 1;
                if (l->iLines[i]->Length())
                    n = p.Wrap(*l->iLines[i], 0, 0, iView.W() - iView.U(48), size, 0, 6, ETrue, step, EFalse);
                if (n < 1) n = 1;
                ROW(ERowLyric, n * step + iView.U(14), NULL, i);
                }
            iTotal += (iBottomY - iTopH) / 2;
            }
        }
    else if (iTab == ENowRelated)
        {
        const RPointerArray<CUiShelf>* sh = NULL;
        TInt st = m.Feed(EFeedRelated, sh);
        if (st != ELoadOk || !sh || sh->Count() == 0)
            ROW(ERowMsg, 60 * u, NULL, st)
        else
            for (TInt s = 0; s < sh->Count(); s++)
                {
                const CUiShelf* shelf = (*sh)[s];
                if (shelf->iTitle->Length()) ROW(ERowTitle, 44 * u, NULL, s);
                for (TInt k = 0; k < shelf->iItems.Count() && k < 6; k++)
                    ROW(ERowItem, 60 * u, shelf->iItems[k], k + 1000 * s);
                }
        }
#undef ROW
    TInt vh = iBottomY - iTopH;
    iScroll.SetMax(iTotal - vh);
    iCurLine = -1;
    if (iTab == ENowLyrics) iCurLine = CurrentLine();
    iTiles->SetBg(Grad((iTopH + iBottomY) / 2));
    iTiles->InvalidateAll();
    }

TInt CUiPlayer::CurrentLine() const
    {
    const CUiLyrics* l = NULL;
    if (iView.Model().Lyrics(l) != ELoadOk || !l || !l->iSynced) return -1;
    TInt ms = iView.Model().PositionMs();
    TInt cur = -1;
    for (TInt i = 0; i < l->iTimes.Count(); i++)
        if (l->iTimes[i] <= ms) cur = i;
    return cur;
    }

void CUiPlayer::FollowLyrics(TBool aAnimate)
    {
    if (!iLyrAuto || iCurLine < 0) return;
    for (TInt r = 0; r < iRowKind.Count(); r++)
        if (iRowKind[r] == ERowLyric && iRowArg[r] == iCurLine)
            {
            TInt target = iRowY[r] - (iBottomY - iTopH) / 3;
            if (aAnimate) iScroll.AnimateTo(target, UiNowUs());
            else iScroll.SetPos(target);
            iView.Redraw();
            return;
            }
    }

void CUiPlayer::ListItem(TUiPainter& aP, const CUiItem& aIt, TInt y, TInt bh, TUint32 aSub, TBool aCur)
    {
    TInt w = iView.W();
    if (aCur) aP.Rect(0, y, w, y + bh, UiBlend(Grad((iTopH + iBottomY) / 2), KUiFg, 100));
    // a small 16:9 picture, like the Android up next list
    TInt aw = iView.U(85), ah = aw * 9 / 16;
    iView.ArtWide(aP, &aIt, iView.U(12), y + (bh - ah) / 2, aw);
    TInt tx = iView.U(12) + aw + iView.U(10), tw = w - tx - iView.U(44);
    aP.TextFit(tx, y + (bh - iView.U(36)) / 2, *aIt.iTitle, KUiFg, iView.U(15), tw);
    const TDesC& sub = aIt.iArtist->Length() ? *aIt.iArtist : *aIt.iSub;
    aP.TextFit(tx, y + (bh - iView.U(36)) / 2 + iView.U(21), sub, aSub, iView.U(12), tw);
    aP.Icon(EIcMore, w - iView.U(24), y + bh / 2, iView.U(18), aSub);
    }

void CUiPlayer::PaintContent(TUiPainter& aP, TInt aY0, TInt aY1)
    {
    MUiModel& m = iView.Model();
    TUint32 bg = Grad((iTopH + iBottomY) / 2);
    TUint32 sub = UiBlend(bg, KUiFg, 650);
    TUint32 dim = UiBlend(bg, KUiFg, 450);
    const RPointerArray<CUiItem>* q = NULL;
    TInt qi = m.Queue(q);
    const CUiLyrics* l = NULL;
    m.Lyrics(l);
    const RPointerArray<CUiShelf>* sh = NULL;
    if (iTab == ENowRelated) m.Feed(EFeedRelated, sh);
    for (TInt r = 0; r < iRowY.Count(); r++)
        {
        TInt y = iRowY[r], h = iRowH[r];
        if (y >= aY1) break;
        if (y + h <= aY0) continue;
        switch (iRowKind[r])
            {
        case ERowHead:
            {
            TBuf<80> head(_L("Up next"));
            TBool any = EFalse;
            if (m.Shuffle()) { head.Append(_L(" (shuffle")); any = ETrue; }
            if (m.Repeat() != EUiRepeatOff)
                {
                head.Append(any ? _L(", ") : _L(" ("));
                head.Append(m.Repeat() == EUiRepeatOne ? _L("repeat one") : _L("repeat all"));
                any = ETrue;
                }
            if (any) head.Append(')');
            aP.Text(iView.U(24), y + iView.U(8), head, sub, iView.U(13), ETrue);
            break;
            }
        case ERowItem:
            if (iRowItem[r])
                ListItem(aP, *iRowItem[r], y, h, sub, iTab == ENowQueue && iRowArg[r] == qi);
            break;
        case ERowLyric:
            if (l && iRowArg[r] < l->iLines.Count())
                {
                TInt i = iRowArg[r];
                TUint32 c = (!l->iSynced || i == iCurLine) ? KUiFg : dim;
                TInt size = iView.U(22);
                aP.Wrap(*l->iLines[i], iView.U(24), y, iView.W() - iView.U(48), size, c, 6, ETrue, size * 13 / 10, ETrue);
                }
            break;
        case ERowTitle:
            if (sh && iRowArg[r] < sh->Count())
                aP.TextFit(iView.U(16), y + iView.U(12), *(*sh)[iRowArg[r]]->iTitle, KUiFg, iView.U(18), iView.W() - iView.U(32), ETrue);
            break;
        case ERowMsg:
            {
            TInt st = iRowArg[r];
            TPtrC t;
            if (iTab == ENowLyrics)
                t.Set(st == ELoadBusy || st == ELoadNone ? _L("Loading the description...") :
                      st == ELoadError ? _L("Could not load the description") : _L("No description"));
            else
                t.Set(st == ELoadBusy || st == ELoadNone ? _L("Loading...") : _L("Nothing related found"));
            aP.Text(iView.U(24), y + iView.U(20), t, dim, iView.U(16));
            break;
            }
        default:
            break;
            }
        }
    }

// ------------------------------------------------------------------ static layer
void CUiPlayer::RenderStaticL()
    {
    UpdateTint();
    iStaticDirty = EFalse;
    CFbsBitGc& gc = iStatic->Gc();
    gc.Reset();
    TUiPainter p(gc, iView.Fonts(), iView.W());
    TInt w = iView.W(), h = iView.H();
    MUiModel& m = iView.Model();
    const CUiItem* it = m.Current();
    // gradient in 8 px bands
    TInt step = iView.U(8);
    for (TInt y = 0; y < h; y += step)
        p.Rect(0, y, w, Min(h, y + step), Grad(y));
    _LIT(KNothing, "Nothing playing");
    const TDesC& title = it ? *it->iTitle : KNothing();
    const TDesC& artist = it ? (it->iArtist->Length() ? *it->iArtist : *it->iSub) : KNullDesC();
    TInt cx = w / 2;
    if (iTab == ENowPlayer)
        {
        p.Icon(EIcDown, iView.U(30), iView.U(28), iView.U(24), KUiFg);
        p.Icon(EIcMore, w - iView.U(28), iView.U(28), iView.U(20), KUiFg);
        TInt a = iView.U(280);
        TInt ax = (w - a) / 2, ay = iView.U(58);
        if (it && it->IsTrack())
            {
            // a video: its 16:9 picture across the screen, centred in the art space
            TInt pw = w - iView.U(32), ph = pw * 9 / 16;
            TInt py = ay + (a - ph) / 2;
            iView.ArtWide(p, it, iView.U(16), py, pw, iView.U(12), Grad(py));
            }
        else
            {
            for (TInt k = 6; k > 0; k--)
                {
                TUint32 c = UiBlend(Grad(ay + a), 0x000000, 120 * (7 - k));
                p.RRect(ax - k + iView.U(2), ay + k * 2, ax + a + k - iView.U(2), ay + a + k * 2, iView.U(8), c);
                }
            if (it) iView.Art(p, it, ax, ay, a);
            else { p.RRect(ax, ay, ax + a, ay + a, iView.U(4), KUiCard2); p.Icon(EIcVideo, ax + a / 2, ay + a / 2, a / 2, KUiDim); }
            }
        TInt y = ay + a + iView.U(20);
        TUint32 bgc = Grad(y);
        TInt tw = w - iView.U(48) - iView.U(100);
        p.TextFit(iView.U(24), y, title, KUiFg, iView.U(22), tw, ETrue);
        p.TextFit(iView.U(24), y + iView.U(30), artist, UiBlend(bgc, KUiFg, 750), iView.U(15), tw);
        // like / dislike pill
        TInt px2 = w - iView.U(24), px1 = px2 - iView.U(88), py = y + iView.U(4);
        p.RRect(px1, py, px2, py + iView.U(40), iView.U(20), UiBlend(bgc, KUiFg, 120));
        TBool liked = it && m.Liked(*it);
        p.Icon(liked ? EIcThumbUpOn : EIcThumbUp, px1 + iView.U(22), py + iView.U(20), iView.U(20), KUiFg);
        p.Icon(EIcThumbDown, px2 - iView.U(22), py + iView.U(20), iView.U(20), KUiFg);
        iSeekY = y + iView.U(70);
        // controls
        iCtrlY = iSeekY + iView.U(62);
        TInt cy = iCtrlY;
        bgc = Grad(cy);
        iView.PlayButton(p, cx, cy, iView.U(72), ETrue, KUiFg, 0x111111);
        p.Icon(EIcPrev, cx - iView.U(74), cy, iView.U(28), KUiFg);
        p.Icon(EIcNext, cx + iView.U(74), cy, iView.U(28), KUiFg);
        TUint32 off = UiBlend(bgc, KUiFg, 550);
        p.Icon(EIcShuffle, iView.U(46), cy, iView.U(22), m.Shuffle() ? KUiFg : off);
        if (m.Shuffle()) p.Circle(iView.U(46), cy + iView.U(17), iView.U(2), KUiFg);
        TInt rep = m.Repeat();
        p.Icon(rep == EUiRepeatOne ? EIcRepeat1 : EIcRepeat, w - iView.U(46), cy, iView.U(22), rep != EUiRepeatOff ? KUiFg : off);
        if (rep != EUiRepeatOff) p.Circle(w - iView.U(46), cy + iView.U(17), iView.U(2), KUiFg);
        // volume
        TInt vy = cy + iView.U(62);
        if (vy + iView.U(14) < h - iView.U(52))
            {
            bgc = Grad(vy);
            p.Icon(EIcMinus, iView.U(40), vy, iView.U(16), off);
            p.Icon(EIcPlus, w - iView.U(40), vy, iView.U(16), off);
            TInt v = m.VolumePermille();
            p.RRect(iView.U(76), vy - iView.U(2), w - iView.U(76), vy + iView.U(2), iView.U(2), UiBlend(bgc, KUiFg, 250));
            p.Rect(iView.U(76), vy - iView.U(2), iView.U(76) + (w - iView.U(152)) * v / 1000, vy + iView.U(2), UiBlend(bgc, KUiFg, 800));
            }
        }
    else
        {
        p.Icon(EIcDown, iView.U(30), iView.U(28), iView.U(24), KUiFg);
        p.Icon(EIcMore, w - iView.U(28), iView.U(28), iView.U(20), KUiFg);
        TInt a = iView.U(48);
        if (it) iView.Art(p, it, iView.U(24), iView.U(56), a);
        TUint32 bgc = Grad(iView.U(80));
        p.TextFit(iView.U(84), iView.U(58), title, KUiFg, iView.U(16), w - iView.U(108), ETrue);
        p.TextFit(iView.U(84), iView.U(80), artist, UiBlend(bgc, KUiFg, 750), iView.U(13), w - iView.U(108));
        iSeekY = iBottomY + iView.U(16);
        iCtrlY = iSeekY + iView.U(44);
        iView.PlayButton(p, cx, iCtrlY, iView.U(56), ETrue, KUiFg, 0x111111);
        p.Icon(EIcPrev, cx - iView.U(72), iCtrlY, iView.U(26), KUiFg);
        p.Icon(EIcNext, cx + iView.U(72), iCtrlY, iView.U(26), KUiFg);
        }
    // tabs UP NEXT / DETAILS (the video's description) / RELATED
    TInt ty = h - iView.U(52);
    for (TInt i = 0; i < 3; i++)
        {
        _LIT(KQ, "UP NEXT"); _LIT(KL, "DETAILS"); _LIT(KR, "RELATED");
        const TDesC& label = i == 0 ? KQ() : (i == 1 ? KL() : KR());
        TInt x1 = w * i / 3, x2 = w * (i + 1) / 3;
        TBool on = iTab == i + 1;
        TUint32 c = on ? KUiFg : UiBlend(Grad(ty + iView.U(26)), KUiFg, 750);
        TInt lw = p.Width(label, iView.U(13), ETrue);
        p.Text((x1 + x2 - lw) / 2, ty + iView.U(18), label, c, iView.U(13), ETrue);
        if (on) p.Rect((x1 + x2 - lw) / 2, ty + iView.U(40), (x1 + x2 + lw) / 2, ty + iView.U(42), KUiFg);
        }
    }

void CUiPlayer::DrawSeek(TUiPainter& aP)
    {
    MUiModel& m = iView.Model();
    TInt w = iView.W();
    TInt y = iSeekY;
    TInt bx1 = iView.U(24), bx2 = w - iView.U(24);
    TInt dur = m.DurationMs();
    if (dur <= 0) dur = 1;
    TInt pos = iSeeking ? iSeekMs : m.PositionMs();
    if (pos > dur) pos = dur;
    TUint32 bgc = Grad(y);
    aP.RRect(bx1, y - iView.U(2), bx2, y + iView.U(2), iView.U(2), UiBlend(bgc, KUiFg, 250));
    TInt avail = Min(m.AvailableMs(), dur);
    if (avail > 0)
        aP.Rect(bx1, y - iView.U(2), bx1 + (TInt)((TInt64)(bx2 - bx1) * avail / dur), y + iView.U(2), UiBlend(bgc, KUiFg, 400));
    TInt px = bx1 + (TInt)((TInt64)(bx2 - bx1) * pos / dur);
    aP.Rect(bx1, y - iView.U(2), px, y + iView.U(2), KUiFg);
    if (iTab == ENowPlayer) aP.Circle(px, y, iView.U(6), KUiFg);
    if (iTab != ENowPlayer) return;
    TUint32 tc = UiBlend(bgc, KUiFg, 700);
    TBuf<16> t;
    UiFmtTime(pos / 1000, t);
    aP.Text(bx1, y + iView.U(10), t, tc, iView.U(12));
    UiFmtTime(m.DurationMs() / 1000, t);
    aP.Text(bx2 - aP.Width(t, iView.U(12)), y + iView.U(10), t, tc, iView.U(12));
    TBuf<40> msg;
    TUint32 mc = tc;
    TInt st = m.PlayState();
    if (st == EUiError) { msg.Copy(_L("Cannot play")); mc = KUiErr; }
    else if (st == EUiLoading)
        {
        TInt b = m.BufferingPercent();
        if (b >= 0) msg.Format(_L("Loading %d%%"), b);
        else msg.Copy(_L("Loading..."));
        }
    if (msg.Length()) aP.TextCentre(w / 2, y + iView.U(10), msg, mc, iView.U(12));
    }

void CUiPlayer::Draw(TUiPainter& aP, const TRect& /*aArea*/)
    {
    if (iStaticDirty)
        {
        TRAPD(err, RenderStaticL());
        if (err != KErrNone) UiLog(_L("player: static render failed %d"), err);
        }
    CFbsBitGc& gc = aP.Gc();
    gc.BitBlt(TPoint(0, 0), iStatic->Bitmap());
    if (iTab != ENowPlayer)
        {
        TRect list(0, iTopH, iView.W(), iBottomY);
        gc.SetClippingRect(list);
        iTiles->Blit(gc, iScroll.Pos(), list);
        if (iDown && !iDragging && !iStopped && iPress.iType != EActNone)
            iView.Veil(gc, iPress.iBox);
        gc.CancelClippingRect();
        }
    else if (iDown && !iDragging && iPress.iType != EActNone && iPress.iType != EActSeek)
        iView.Veil(gc, iPress.iBox);
    DrawSeek(aP);
    }

// ------------------------------------------------------------------ input
TBool CUiPlayer::Hit(const TPoint& aPt, TUiAction& a)
    {
    a = TUiAction();
    TInt w = iView.W(), h = iView.H();
    TInt x = aPt.iX, y = aPt.iY;
    TInt cx = w / 2;
#define BOX(t, x1, y1, x2, y2) if (x >= (x1) && x < (x2) && y >= (y1) && y < (y2)) \
        { a.iType = (t); a.iBox = TRect((x1), (y1), (x2), (y2)); return ETrue; }
    TInt ty = h - iView.U(52);
    for (TInt i = 0; i < 3; i++)
        if (y >= ty && x >= w * i / 3 && x < w * (i + 1) / 3)
            { a.iType = EActNowTab; a.iArg = i + 1; a.iBox = TRect(w * i / 3, ty, w * (i + 1) / 3, h); return ETrue; }
    BOX(EActNowClose, 0, 0, iView.U(60), iView.U(56));
    BOX(EActPlayerMenu, w - iView.U(60), 0, w, iView.U(56));
    TInt sy = iSeekY;
    if (x >= iView.U(14) && x < w - iView.U(14) && y >= sy - iView.U(20) && y < sy + iView.U(20))
        { a.iType = EActSeek; return ETrue; }
    TInt cy = iCtrlY;
    if (iTab == ENowPlayer)
        {
        TInt py = sy - iView.U(66);            // like pill top (y + 4 where seek = y + 70)
        TInt px2 = w - iView.U(24), px1 = px2 - iView.U(88);
        BOX(EActLike, px1 - iView.U(4), py - iView.U(6), px1 + iView.U(44), py + iView.U(46));
        BOX(EActDislike, px1 + iView.U(44), py - iView.U(6), px2 + iView.U(4), py + iView.U(46));
        BOX(EActToggle, cx - iView.U(40), cy - iView.U(40), cx + iView.U(40), cy + iView.U(40));
        BOX(EActPrev, cx - iView.U(102), cy - iView.U(34), cx - iView.U(42), cy + iView.U(34));
        BOX(EActNext, cx + iView.U(42), cy - iView.U(34), cx + iView.U(102), cy + iView.U(34));
        BOX(EActShuffle, iView.U(14), cy - iView.U(30), iView.U(76), cy + iView.U(30));
        BOX(EActRepeat, w - iView.U(76), cy - iView.U(30), w - iView.U(14), cy + iView.U(30));
        TInt vy = cy + iView.U(62);
        if (y >= vy - iView.U(20) && y < vy + iView.U(20))
            {
            if (x < iView.U(76)) { a.iType = EActVol; a.iArg = -1; a.iBox = TRect(0, vy - iView.U(20), iView.U(76), vy + iView.U(20)); return ETrue; }
            if (x >= w - iView.U(76)) { a.iType = EActVol; a.iArg = 1; a.iBox = TRect(w - iView.U(76), vy - iView.U(20), w, vy + iView.U(20)); return ETrue; }
            }
        return EFalse;
        }
    BOX(EActToggle, cx - iView.U(32), cy - iView.U(32), cx + iView.U(32), cy + iView.U(32));
    BOX(EActPrev, cx - iView.U(100), cy - iView.U(30), cx - iView.U(36), cy + iView.U(30));
    BOX(EActNext, cx + iView.U(36), cy - iView.U(30), cx + iView.U(100), cy + iView.U(30));
    if (y >= iView.U(50) && y < iTopH)
        { a.iType = EActNowTab; a.iArg = iTab; a.iBox = TRect(0, iView.U(50), w, iTopH); return ETrue; }
    if (y >= iTopH && y < iBottomY)
        {
        TInt c = y - iTopH + iScroll.Pos();
        for (TInt r = 0; r < iRowY.Count(); r++)
            if (c >= iRowY[r] && c < iRowY[r] + iRowH[r])
                {
                if (iRowKind[r] != ERowItem || !iRowItem[r]) return EFalse;
                TInt top = iTopH + iRowY[r] - iScroll.Pos();
                TBool menu = x >= w - iView.U(44);
                if (iTab == ENowQueue)
                    { a.iType = menu ? EActQMenu : EActJump; a.iArg = iRowArg[r]; }
                else
                    { a.iType = menu ? EActItemMenu : EActOpen; a.iItem = iRowItem[r]; a.iList = NULL; }
                a.iBox = menu ? TRect(w - iView.U(44), top, w, top + iRowH[r]) : TRect(0, top, w - iView.U(44), top + iRowH[r]);
                return ETrue;
                }
        }
#undef BOX
    return EFalse;
    }

void CUiPlayer::PointerDown(const TPoint& aPt, TInt64 aT)
    {
    iDown = ETrue;
    iDownPt = aPt;
    iDownT = aT;
    iDragging = EFalse;
    iStopped = EFalse;
    iListTouch = iTab != ENowPlayer && aPt.iY >= iTopH && aPt.iY < iBottomY;
    if (iListTouch) iStopped = iScroll.Down(aT, aPt.iY);
    Hit(aPt, iPress);
    if (iPress.iType == EActSeek)
        {
        iSeeking = ETrue;
        PointerDrag(aPt, aT);
        }
    iView.Redraw();
    }

void CUiPlayer::PointerDrag(const TPoint& aPt, TInt64 aT)
    {
    if (!iDown) return;
    if (iSeeking)
        {
        TInt bx1 = iView.U(24), bx2 = iView.W() - iView.U(24);
        TInt x = Max(bx1, Min(bx2, aPt.iX));
        iSeekMs = (TInt)((TInt64)(x - bx1) * iView.Model().DurationMs() / (bx2 - bx1));
        iView.Redraw();
        return;
        }
    if (!iDragging)
        {
        if (Abs(aPt.iX - iDownPt.iX) < iView.U(10) && Abs(aPt.iY - iDownPt.iY) < iView.U(10)) return;
        iDragging = ETrue;
        }
    if (iListTouch)
        {
        iScroll.Drag(aT, aPt.iY);
        if (iTab == ENowLyrics) iLyrAuto = EFalse;
        }
    iView.Redraw();
    }

void CUiPlayer::PointerUp(const TPoint& aPt, TInt64 aT)
    {
    if (!iDown) return;
    iDown = EFalse;
    if (iSeeking)
        {
        iSeeking = EFalse;
        iView.Model().Command(ECmdSeekMs, NULL, iSeekMs);
        iView.Redraw();
        return;
        }
    if (iDragging)
        {
        if (iListTouch) iScroll.Up(aT, aPt.iY);
        // a swipe down on the player closes it (like the down arrow)
        else if (aPt.iY - iDownPt.iY > iView.U(120) && Abs(aPt.iX - iDownPt.iX) < iView.U(80))
            {
            TUiAction a;
            a.iType = EActNowClose;
            iView.DoAction(a);
            }
        iDragging = EFalse;
        iView.Redraw();
        return;
        }
    if (iStopped || iPress.iType == EActNone) { iView.Redraw(); return; }
    TUiAction a = iPress;
    iPress.iType = EActNone;
    if (aT - iDownT > 600000 && a.iType == EActJump) a.iType = EActQMenu;
    if (a.iType == EActNowTab)
        SetTab(a.iArg);
    else
        {
        if (a.iType == EActLike || a.iType == EActDislike) a.iItem = iView.Model().Current();
        iView.DoAction(a);
        }
    iView.Redraw();
    }

TBool CUiPlayer::Animate(TInt64 aNow)
    {
    return iScroll.Step(aNow);
    }

TBool CUiPlayer::Busy() const
    {
    return iDown || iScroll.Moving();
    }

TBool CUiPlayer::Key(TInt aScan)
    {
    if (iTab != ENowPlayer && (aScan == EStdKeyUpArrow || aScan == EStdKeyDownArrow))
        {
        iScroll.AnimateTo(iScroll.Pos() + iView.U(120) * (aScan == EStdKeyDownArrow ? 1 : -1), UiNowUs());
        if (iTab == ENowLyrics) iLyrAuto = EFalse;
        iView.Redraw();
        return ETrue;
        }
    return EFalse;
    }

TBool CUiPlayer::Idle()
    {
    if (iTab == ENowPlayer) return EFalse;
    return iTiles->Prerender(iScroll.Pos(), iBottomY - iTopH, iTotal);
    }

void CUiPlayer::Activated()
    {
    iVisible = ETrue;
    iStaticDirty = ETrue;
    BuildList();
    if (iTab == ENowLyrics) { iLyrAuto = ETrue; FollowLyrics(EFalse); }
    }

void CUiPlayer::Deactivated()
    {
    iVisible = EFalse;
    iDown = EFalse;
    iSeeking = EFalse;
    iScroll.Stop();
    }

void CUiPlayer::ModelChanged(TInt aWhat, TInt aFeed)
    {
    if (aWhat & EChgPlayer)
        {
        iStaticDirty = ETrue;
        if (iTab == ENowRelated)
            iView.Model().Request(EFeedRelated, iView.Model().Current(), KNullDesC, 0);
        if (iTab != ENowPlayer) BuildList();
        }
    if ((aWhat & EChgQueue) && iTab == ENowQueue) BuildList();
    if ((aWhat & EChgLyrics) && iTab == ENowLyrics) { BuildList(); FollowLyrics(EFalse); }
    if ((aWhat & EChgFeed) && (aFeed == EFeedRelated || aFeed < 0) && iTab == ENowRelated) BuildList();
    if ((aWhat & EChgPosition) && iTab == ENowLyrics)
        {
        TInt cur = CurrentLine();
        if (cur != iCurLine)
            {
            // repaint the old and the new current line only
            for (TInt r = 0; r < iRowKind.Count(); r++)
                if (iRowKind[r] == ERowLyric && (iRowArg[r] == cur || iRowArg[r] == iCurLine))
                    iTiles->Invalidate(iRowY[r], iRowY[r] + iRowH[r]);
            iCurLine = cur;
            if (!iDown) FollowLyrics(ETrue);
            }
        }
    if (iVisible && (aWhat & (EChgPlayer | EChgPosition | EChgQueue | EChgLyrics | EChgFeed)))
        iView.Redraw();
    }

void CUiPlayer::ThumbReady(const TDesC8& aUrl)
    {
    const CUiItem* it = iView.Model().Current();
    if (it && *it->iThumb == aUrl) iStaticDirty = ETrue;
    for (TInt r = 0; r < iRowItem.Count(); r++)
        if (iRowItem[r] && *iRowItem[r]->iThumb == aUrl)
            iTiles->Invalidate(iRowY[r], iRowY[r] + iRowH[r]);
    }
