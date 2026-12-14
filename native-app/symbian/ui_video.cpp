// ui_video: see ui_video.h
#include <eikenv.h>
#include <eikappui.h>
#include <aknappui.h>
#include <gdi.h>
#include <akndef.h>
#include "ui_video.h"
#include "log.h"

const TRgb KBg(0x000000);
const TRgb KBar(0x181818);
const TRgb KText(0xf1f1f1);
const TRgb KDim(0xaaaaaa);
const TRgb KRed(0x0000ff);          // TRgb is 0xBBGGRR: pure red
const TRgb KTrack(0x555555);
const TInt KTickUs = 500000;
const TInt KBarsTicks = 8;          // 4 s

CVideoScreen* CVideoScreen::NewL(MVideoScreenObserver& aObs)
{
    CVideoScreen* s = new (ELeave) CVideoScreen(aObs);
    CleanupStack::PushL(s);
    s->ConstructL();
    CleanupStack::Pop(s);
    return s;
}

CVideoScreen::CVideoScreen(MVideoScreenObserver& aObs)
    : iObs(aObs), iVp(NULL), iTick(NULL), iState(EIdle), iShown(EFalse), iLandscape(EFalse), iBars(ETrue),
      iBarsTicks(0), iStartMs(0), iPosMs(0), iDurMs(0), iVolStep(5), iPermille(-1), iDown(EBtnNone),
      iSeeking(EFalse), iSeekMs(0), iBaseMs(0), iTotalMs(0), iLastWin(ETrue), iStream(EFalse)
{
}

void CVideoScreen::ConstructL()
{
    CreateWindowL();
    EnableDragEvents();
    Window().SetPointerGrab(ETrue);
    Window().SetBackgroundColor(KBg);
    iTick = CPeriodic::NewL(CActive::EPriorityStandard);
    SetExtentToWholeScreen();
    MakeVisible(EFalse);
    ActivateL();
    iQuality.Copy(_L("360p"));
}

CVideoScreen::~CVideoScreen()
{
    if (iShown) iEikonEnv->EikAppUi()->RemoveFromStack(this);
    CloseVideo();
    delete iTick;
}

// ------------------------------------------------------------------ show / hide
void CVideoScreen::ShowL(const TDesC& aTitle, const TDesC& aSub)
{
    iTitle.Copy(aTitle.Left(iTitle.MaxLength()));
    iSub.Copy(aSub.Left(iSub.MaxLength()));
    iMsg.Zero();
    iPermille = -1;
    iPosMs = 0;
    iDurMs = 0;
    iBaseMs = iTotalMs = 0;
    iLastWin = ETrue;
    iStream = EFalse;
    if (iState != EPlaying && iState != EPaused) iState = EFetching;
    if (!iShown) {
        iEikonEnv->EikAppUi()->AddToStackL(this, ECoeStackPriorityDialog);
        iShown = ETrue;
        SetExtentToWholeScreen();
        Window().SetOrdinalPosition(0);
        MakeVisible(ETrue);
        if (!iTick->IsActive()) iTick->Start(KTickUs, KTickUs, TCallBack(TickCb, this));
        LogLine("video: screen shown");
    }
    Layout();
    DrawDeferred();
}

void CVideoScreen::Hide()
{
    if (!iShown) return;
    CloseVideo();
    iState = EIdle;
    iTick->Cancel();
    if (iLandscape) SetLandscape(EFalse);
    MakeVisible(EFalse);
    iEikonEnv->EikAppUi()->RemoveFromStack(this);
    iShown = EFalse;
    LogLine("video: screen hidden");
}

void CVideoScreen::SetProgress(const TDesC& aText, TInt aPermille)
{
    iMsg.Copy(aText.Left(iMsg.MaxLength()));
    iPermille = aPermille;
    if (iState < EOpening || iState == EFailed) iState = EFetching;
    DrawDeferred();
}

void CVideoScreen::SetMessage(const TDesC& aText)
{
    iMsg.Copy(aText.Left(iMsg.MaxLength()));
    iPermille = -1;
    DrawDeferred();
}

void CVideoScreen::SetLandscape(TBool aOn)
{
    if (aOn == iLandscape) return;
    iLandscape = aOn;
    CAknAppUi* ui = static_cast<CAknAppUi*>(iEikonEnv->EikAppUi());
    TRAPD(err, ui->SetOrientationL(aOn ? CAknAppUiBase::EAppUiOrientationLandscape
                                       : CAknAppUiBase::EAppUiOrientationPortrait));
    LogF("video: %s (%d)", aOn ? "landscape" : "portrait", err);
    if (err != KErrNone) iLandscape = !aOn;
    ShowBars(ETrue);
    SetExtentToWholeScreen();       // SizeChanged lays out and places the video
}

// ------------------------------------------------------------------ player
void CVideoScreen::SetWindow(TInt aBaseMs, TInt aTotalMs, TBool aLast, TBool aStream)
{
    iBaseMs = Max(0, aBaseMs);
    iTotalMs = Max(0, aTotalMs);
    iLastWin = aLast;
    iStream = aStream;
}

void CVideoScreen::ShowLoading()
{
    iState = EFetching;
    iMsg.Copy(_L("Loading"));
    iPermille = -1;
    DrawDeferred();
}

void CVideoScreen::OpenL(const TDesC& aPath, TInt aStartMs)
{
    CloseVideo();
    iPath = aPath;
    iStartMs = aStartMs;
    iFrame = TSize(0, 0);
    iMsg.Zero();
    iPermille = -1;
    Layout();
    CCoeEnv* env = CCoeEnv::Static();
    iVp = CVideoPlayerUtility::NewL(*this, EMdaPriorityNormal, EMdaPriorityPreferenceTimeAndQuality,
                                    env->WsSession(), *env->ScreenDevice(), Window(), iVideoArea,
                                    iVideoArea);
    iState = EOpening;
    LogLine("video: open");
    iVp->OpenFileL(aPath);
    DrawDeferred();
}

void CVideoScreen::CloseVideo()
{
    if (!iVp) return;
    iVp->Stop();
    iVp->Close();
    delete iVp;
    iVp = NULL;
    if (iState != EFailed) iState = EIdle;
}

void CVideoScreen::MvpuoOpenComplete(TInt aError)
{
    LogF("video: open complete %d", aError);
    if (aError != KErrNone) { Fail(aError, _L("The phone cannot open this video")); return; }
    iVp->Prepare();
}

void CVideoScreen::MvpuoPrepareComplete(TInt aError)
{
    LogF("video: prepared %d", aError);
    if (aError != KErrNone) { Fail(aError, _L("The phone cannot play this video")); return; }
    TRAP_IGNORE(iVp->VideoFrameSizeL(iFrame));
    TRAP_IGNORE(iDurMs = (TInt)(iVp->DurationL().Int64() / 1000));
    LogF("video: frame %dx%d, %d ms", iFrame.iWidth, iFrame.iHeight, iDurMs);
    SetVolumeStep(iVolStep);
    PlaceVideo();
    if (iStartMs > 0) TRAP_IGNORE(iVp->SetPositionL(TTimeIntervalMicroSeconds((TInt64)iStartMs * 1000)));
    iPosMs = iStartMs;
    iState = EReady;
    Resume();
}

void CVideoScreen::MvpuoFrameReady(CFbsBitmap& /*aFrame*/, TInt /*aError*/) {}

void CVideoScreen::MvpuoPlayComplete(TInt aError)
{
    LogF("video: play complete %d", aError);
    if (aError != KErrNone) { Fail(aError, _L("Playback stopped with an error")); return; }
    if (!iLastWin) {                // a stream: the next window follows
        iPosMs = iDurMs;
        ShowLoading();
        iObs.VideoWindowEnded();
        return;
    }
    iState = EEnded;
    iPosMs = iDurMs;
    ShowBars(ETrue);
    DrawDeferred();
    iObs.VideoEnded();
}

void CVideoScreen::MvpuoEvent(const TMMFEvent& aEvent)
{
    LogF("video: event %x %d", aEvent.iEventType.iUid, aEvent.iErrorCode);
}

void CVideoScreen::Fail(TInt aErr, const TDesC& aText)
{
    LogF("video: failed %d", aErr);
    CloseVideo();
    iState = EFailed;
    iMsg.Copy(aText.Left(iMsg.MaxLength() - 12));
    iMsg.AppendFormat(_L(" (%d)"), aErr);
    ShowBars(ETrue);
    DrawDeferred();
    iObs.VideoError(aErr);
}

void CVideoScreen::Pause()
{
    if (!iVp || iState != EPlaying) return;
    TRAPD(err, iVp->PauseL());
    if (err == KErrNone) iState = EPaused;
    ShowBars(ETrue);
    DrawDeferred();
}

void CVideoScreen::Resume()
{
    if (!iVp) return;
    if (iState == EEnded && iStream && iBaseMs > 0) {   // a stream ended: from the start again
        ShowLoading();
        iObs.VideoSeek(0);
        return;
    }
    if (iState == EEnded) {
        TRAP_IGNORE(iVp->SetPositionL(TTimeIntervalMicroSeconds(0)));
        iPosMs = 0;
    }
    if (iState != EReady && iState != EPaused && iState != EEnded) return;
    iVp->Play();
    iState = EPlaying;
    if (iLandscape) iBarsTicks = KBarsTicks;
    DrawDeferred();
    iObs.VideoStarted();
}

void CVideoScreen::TogglePlay()
{
    if (iState == EPlaying) Pause();
    else Resume();
}

void CVideoScreen::SetVolumeStep(TInt aStep)
{
    iVolStep = Max(0, Min(10, aStep));
    if (!iVp || iState < EReady) return;
    TInt max = iVp->MaxVolume();
    TRAP_IGNORE(iVp->SetVolumeL(max * iVolStep / 10));
}

void CVideoScreen::VolumeKey(TInt aDir)
{
    SetVolumeStep(iVolStep + aDir);
    iObs.VideoVolume(iVolStep);
    TBuf<24> t;
    t.Format(_L("Volume %d"), iVolStep);
    iMsg.Copy(t);
    DrawDeferred();
}

void CVideoScreen::MediaKey(TInt aCmd)
{
    switch (aCmd) {
    case 1: Resume(); break;
    case 2: Pause(); break;
    case 6: TogglePlay(); break;
    case 4: iObs.VideoNext(); break;
    default: break;
    }
}

// ------------------------------------------------------------------ layout
void CVideoScreen::SizeChanged()
{
    Layout();
    PlaceVideo();
    DrawDeferred();
}

void CVideoScreen::HandleResourceChange(TInt aType)
{
    CCoeControl::HandleResourceChange(aType);
    if (aType == KEikDynamicLayoutVariantSwitch) SetExtentToWholeScreen();
}

void CVideoScreen::Layout()
{
    TSize s = Size();
    TInt w = s.iWidth, h = s.iHeight;
    if (w <= 0 || h <= 0) return;
    if (!iLandscape || w < h) {
        // portrait: 16:9 band on top, text, seek bar, buttons
        TInt vh = w * 9 / 16;
        iVideoArea = TRect(0, 0, w, vh);
        iTopBar = TRect();
        iBottomBar = TRect();
        TInt y = vh + 96;
        iSeek = TRect(16, y, w - 16, y + 40);
        y += 64;
        TInt bw = w / EBtnCount;
        for (TInt i = 0; i < EBtnCount; i++) iBtn[i] = TRect(i * bw, y, (i + 1) * bw, y + 72);
    } else {
        iVideoArea = TRect(0, 0, w, h);
        iTopBar = TRect(0, 0, w, 52);
        iBottomBar = TRect(0, h - 84, w, h);
        iSeek = TRect(16, h - 84, w - 16, h - 52);
        TInt bw = 72;
        iBtn[EBtnBack] = TRect(0, 0, bw, 52);
        iBtn[EBtnMenu] = TRect(w - bw, 0, w, 52);
        TInt x = (w - 3 * bw) / 2;
        iBtn[EBtnRotate] = TRect(x, h - 52, x + bw, h);
        iBtn[EBtnPlay] = TRect(x + bw, h - 52, x + 2 * bw, h);
        iBtn[EBtnNext] = TRect(x + 2 * bw, h - 52, x + 3 * bw, h);
    }
    // fit the frame into the area, aspect kept
    iVideoRect = iVideoArea;
    if (iFrame.iWidth > 0 && iFrame.iHeight > 0) {
        TInt aw = iVideoArea.Width(), ah = iVideoArea.Height();
        TInt fw = aw, fh = aw * iFrame.iHeight / iFrame.iWidth;
        if (fh > ah) { fh = ah; fw = ah * iFrame.iWidth / iFrame.iHeight; }
        TPoint tl(iVideoArea.iTl.iX + (aw - fw) / 2, iVideoArea.iTl.iY + (ah - fh) / 2);
        iVideoRect = TRect(tl, TSize(fw, fh));
    }
}

void CVideoScreen::PlaceVideo()
{
    if (!iVp || iState < EReady) return;
    Layout();
    TPoint off = PositionRelativeToScreen();
    TRect win(iVideoRect);
    win.Move(off);
    TRect clip(win);
    if (iLandscape && iBars) {
        // keep the bars free: the video is clipped to the band between them
        TRect band(0, iTopBar.iBr.iY, Size().iWidth, iBottomBar.iTl.iY);
        band.Move(off);
        clip.Intersection(band);
    }
    CCoeEnv* env = CCoeEnv::Static();
    TRAPD(err, iVp->SetDisplayWindowL(env->WsSession(), *env->ScreenDevice(), Window(), win, clip));
    if (iFrame.iWidth > 0 && iFrame.iHeight > 0) {
        TReal32 sx = 100.0f * iVideoRect.Width() / iFrame.iWidth;
        TReal32 sy = 100.0f * iVideoRect.Height() / iFrame.iHeight;
        TRAPD(e2, iVp->SetScaleFactorL(sx, sy, ETrue));
        if (e2 != KErrNone) LogF("video: scale %d", e2);
    }
    LogF("video: window %d,%d %dx%d (%d)", win.iTl.iX, win.iTl.iY, win.Width(), win.Height(), err);
}

void CVideoScreen::ShowBars(TBool aOn)
{
    iBarsTicks = KBarsTicks;
    if (aOn == iBars) return;
    iBars = aOn;
    if (iLandscape) PlaceVideo();
    DrawDeferred();
}

// ------------------------------------------------------------------ clock
TInt CVideoScreen::TickCb(TAny* aSelf)
{
    static_cast<CVideoScreen*>(aSelf)->Tick();
    return 0;
}

void CVideoScreen::Tick()
{
    if (iVp && iState == EPlaying && !iSeeking) {
        TRAP_IGNORE(iPosMs = (TInt)(iVp->PositionL().Int64() / 1000));
        if (iMsg.Length() && iMsg.Left(6) == _L("Volume") && iBarsTicks < KBarsTicks - 3) iMsg.Zero();
        if (iStream) iObs.VideoPosition(iBaseMs + iPosMs);
    }
    if (iLandscape && iBars && iState == EPlaying && !iSeeking && iDown == EBtnNone) {
        if (--iBarsTicks <= 0) ShowBars(EFalse);
    }
    if (iState == EPlaying || iSeeking) DrawDeferred();
}

// ------------------------------------------------------------------ touch and keys
TInt CVideoScreen::HitButton(const TPoint& aPt) const
{
    if (iLandscape && !iBars) return EBtnNone;
    for (TInt i = 0; i < EBtnCount; i++) {
        if (iLandscape && iBtn[i].IsEmpty()) continue;
        if (iBtn[i].Contains(aPt)) return i;
    }
    return EBtnNone;
}

TBool CVideoScreen::HitSeek(const TPoint& aPt) const
{
    if (TotalMs() <= 0 || (iLandscape && !iBars)) return EFalse;
    TRect r(iSeek);
    r.Grow(0, 8);
    return r.Contains(aPt);
}

TInt CVideoScreen::SeekMsAt(TInt aX) const
{
    TInt x = Max(iSeek.iTl.iX, Min(iSeek.iBr.iX, aX)) - iSeek.iTl.iX;
    return (TInt)((TInt64)TotalMs() * x / Max(1, iSeek.Width()));
}

void CVideoScreen::HandlePointerEventL(const TPointerEvent& aEvent)
{
    TPoint pt = aEvent.iPosition;
    switch (aEvent.iType) {
    case TPointerEvent::EButton1Down:
        iDown = HitButton(pt);
        if (iDown == EBtnNone && HitSeek(pt) && (iVp || iStream)) {
            iSeeking = ETrue;
            iSeekMs = SeekMsAt(pt.iX);
        }
        iBarsTicks = KBarsTicks;
        DrawDeferred();
        break;
    case TPointerEvent::EDrag:
        if (iSeeking) { iSeekMs = SeekMsAt(pt.iX); DrawDeferred(); }
        break;
    case TPointerEvent::EButton1Up:
        if (iSeeking) {
            iSeeking = EFalse;
            iSeekMs = SeekMsAt(pt.iX);
            SeekTo(iSeekMs);
            DrawDeferred();
        } else if (iDown != EBtnNone) {
            TInt b = iDown;
            iDown = EBtnNone;
            DrawDeferred();
            if (HitButton(pt) == b) Press(b);
        } else if (iLandscape) {
            ShowBars(!iBars);
        }
        break;
    default:
        break;
    }
}

// The Helix video controller ignores SetPositionL while it plays (the bar only moved
// when paused), so pause, move, and play again.
void CVideoScreen::SeekTo(TInt aMs)
{
    TInt local = aMs - iBaseMs;
    // inside the open file (a whole file, or the stream window that holds aMs)
    if (iVp && iState >= EReady && local >= 0 && (local < iDurMs - 300 || iLastWin)) {
        TBool wasPlaying = (iState == EPlaying);
        if (wasPlaying) TRAP_IGNORE(iVp->PauseL());
        TRAPD(err, iVp->SetPositionL(TTimeIntervalMicroSeconds((TInt64)local * 1000)));
        LogF("video: seek %d ms (%d)%s", aMs, err, wasPlaying ? " while playing" : "");
        iPosMs = local;
        if (wasPlaying) iVp->Play();
        else if (iState == EEnded) iState = EPaused;
        return;
    }
    if (!iStream) return;
    // elsewhere in a stream: the model gets a window from there
    LogF("video: seek %d ms outside the window", aMs);
    if (iVp) TRAP_IGNORE(iVp->PauseL());
    iPosMs = local;
    ShowLoading();
    iObs.VideoSeek(aMs);
}

void CVideoScreen::Press(TInt aBtn)
{
    switch (aBtn) {
    case EBtnBack: iObs.VideoBack(); break;
    case EBtnPlay: TogglePlay(); break;
    case EBtnNext: iObs.VideoNext(); break;
    case EBtnRotate: SetLandscape(!iLandscape); break;
    case EBtnMenu: iObs.VideoMenu(); break;
    default: break;
    }
}

TKeyResponse CVideoScreen::OfferKeyEventL(const TKeyEvent& aKey, TEventCode aType)
{
    if (!iShown) return EKeyWasNotConsumed;
    if (aType != EEventKey) return EKeyWasConsumed;
    switch (aKey.iCode) {
    case EKeyEscape:
    case EKeyBackspace:
    case EKeyDevice1:           // right softkey
        iObs.VideoBack();
        break;
    case EKeyDevice3:
        TogglePlay();
        break;
    default:
        break;
    }
    return EKeyWasConsumed;
}

// ------------------------------------------------------------------ drawing (state only)
void CVideoScreen::Time(TInt aMs, TDes& aOut)
{
    TInt s = Max(0, aMs / 1000);
    if (s >= 3600) aOut.Format(_L("%d:%02d:%02d"), s / 3600, (s / 60) % 60, s % 60);
    else aOut.Format(_L("%d:%02d"), s / 60, s % 60);
}

void CVideoScreen::DrawSeek(CWindowGc& aGc) const
{
    const CFont* f = iEikonEnv->AnnotationFont();
    TInt pos = iSeeking ? iSeekMs : iBaseMs + iPosMs;
    TInt dur = TotalMs();
    TInt y = iSeek.iTl.iY + 10;
    TInt x0 = iSeek.iTl.iX, x1 = iSeek.iBr.iX;
    TInt xp = dur > 0 ? x0 + (TInt)((TInt64)(x1 - x0) * Max(0, Min(pos, dur)) / dur) : x0;
    aGc.SetPenStyle(CGraphicsContext::ENullPen);
    aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    aGc.SetBrushColor(KTrack);
    aGc.DrawRect(TRect(x0, y - 2, x1, y + 2));
    aGc.SetBrushColor(KRed);
    aGc.DrawRect(TRect(x0, y - 2, xp, y + 2));
    TInt r = iSeeking ? 10 : 7;
    aGc.DrawEllipse(TRect(xp - r, y - r, xp + r, y + r));
    TBuf<20> a, b;
    Time(pos, a);
    Time(dur, b);
    aGc.UseFont(f);
    aGc.SetBrushStyle(CGraphicsContext::ENullBrush);
    aGc.SetPenStyle(CGraphicsContext::ESolidPen);
    aGc.SetPenColor(KDim);
    TInt ty = y + 14 + f->AscentInPixels();
    aGc.DrawText(a, TPoint(x0, ty));
    aGc.DrawText(b, TPoint(x1 - f->TextWidthInPixels(b), ty));
    aGc.DiscardFont();
}

void CVideoScreen::DrawButton(CWindowGc& aGc, TInt aBtn) const
{
    const TRect& b = iBtn[aBtn];
    if (b.IsEmpty()) return;
    if (!iLandscape) {
        // portrait: Android style round dark buttons (the play button white)
        TInt d = Min(b.Width(), b.Height()) - 16;
        TRect pill(b.Center() - TPoint(d / 2, d / 2), TSize(d, d));
        aGc.SetPenStyle(CGraphicsContext::ENullPen);
        aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        TBool play = aBtn == EBtnPlay;
        aGc.SetBrushColor(iDown == aBtn ? TRgb(0x3f3f3f) : (play ? KText : TRgb(0x272727)));
        aGc.DrawEllipse(pill);
    } else if (iDown == aBtn) {
        aGc.SetPenStyle(CGraphicsContext::ENullPen);
        aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        aGc.SetBrushColor(TRgb(0x404040));
        aGc.DrawRect(b);
    }
    TPoint c = b.Center();
    aGc.SetPenStyle(CGraphicsContext::ESolidPen);
    aGc.SetPenColor(KText);
    aGc.SetPenSize(TSize(3, 3));
    aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    aGc.SetBrushColor(KText);
    switch (aBtn) {
    case EBtnBack: {
        aGc.DrawLine(c + TPoint(6, -10), c + TPoint(-4, 0));
        aGc.DrawLine(c + TPoint(-4, 0), c + TPoint(6, 10));
        break;
    }
    case EBtnPlay:
        if (!iLandscape && iDown != aBtn) {
            // dark mark on the white button
            aGc.SetPenColor(KBg);
            aGc.SetBrushColor(KBg);
        }
        if (iState == EPlaying) {
            aGc.SetPenStyle(CGraphicsContext::ENullPen);
            aGc.DrawRect(TRect(c + TPoint(-9, -12), c + TPoint(-3, 12)));
            aGc.DrawRect(TRect(c + TPoint(3, -12), c + TPoint(9, 12)));
        } else {
            TPoint p[3] = { c + TPoint(-8, -13), c + TPoint(12, 0), c + TPoint(-8, 13) };
            aGc.SetPenSize(TSize(1, 1));
            aGc.DrawPolygon(p, 3);
        }
        break;
    case EBtnNext: {
        TPoint p[3] = { c + TPoint(-10, -11), c + TPoint(5, 0), c + TPoint(-10, 11) };
        aGc.SetPenSize(TSize(1, 1));
        aGc.DrawPolygon(p, 3);
        aGc.SetPenStyle(CGraphicsContext::ENullPen);
        aGc.DrawRect(TRect(c + TPoint(6, -11), c + TPoint(10, 11)));
        break;
    }
    case EBtnRotate: {
        aGc.SetBrushStyle(CGraphicsContext::ENullBrush);
        aGc.SetPenSize(TSize(2, 2));
        if (iLandscape) aGc.DrawRect(TRect(c + TPoint(-8, -13), c + TPoint(8, 13)));
        else aGc.DrawRect(TRect(c + TPoint(-13, -8), c + TPoint(13, 8)));
        break;
    }
    case EBtnMenu: {
        aGc.SetPenStyle(CGraphicsContext::ENullPen);
        for (TInt i = -1; i <= 1; i++) aGc.DrawEllipse(TRect(c + TPoint(i * 9 - 3, -3), c + TPoint(i * 9 + 3, 3)));
        break;
    }
    default:
        break;
    }
    aGc.SetPenSize(TSize(1, 1));
}

static void Clipped(CWindowGc& aGc, const CFont* aF, const TDesC& aText, TPoint aAt, TInt aWidth)
{
    TInt n = aF->TextCount(aText, aWidth);
    if (n >= aText.Length()) { aGc.DrawText(aText, aAt); return; }
    TBuf<170> t(aText.Left(Max(0, n - 1)));
    t.Append(TChar(0x2026));
    aGc.DrawText(t, aAt);
}

void CVideoScreen::Draw(const TRect& /*aRect*/) const
{
    CWindowGc& gc = SystemGc();
    TRect all(Rect());
    TBool video = iVp && iState >= EReady && iState != EFailed;
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(KBg);
    if (!video) {
        gc.DrawRect(all);
    } else {
        // black around the video only: the player draws inside iVideoRect
        TRect v(iVideoRect);
        gc.DrawRect(TRect(all.iTl.iX, all.iTl.iY, all.iBr.iX, v.iTl.iY));
        gc.DrawRect(TRect(all.iTl.iX, v.iBr.iY, all.iBr.iX, all.iBr.iY));
        gc.DrawRect(TRect(all.iTl.iX, v.iTl.iY, v.iTl.iX, v.iBr.iY));
        gc.DrawRect(TRect(v.iBr.iX, v.iTl.iY, all.iBr.iX, v.iBr.iY));
    }
    const CFont* big = iEikonEnv->LegendFont();
    const CFont* small = iEikonEnv->AnnotationFont();
    // message / progress in the video area (before the video exists, or an error)
    if (!video || iMsg.Length()) {
        TRect a(iVideoArea);
        TInt cy = a.Center().iY;
        if (iMsg.Length()) {
            gc.UseFont(small);
            gc.SetBrushStyle(CGraphicsContext::ENullBrush);
            gc.SetPenStyle(CGraphicsContext::ESolidPen);
            gc.SetPenColor(iState == EFailed ? TRgb(0x8080ff) : KText);
            TInt tw = small->TextWidthInPixels(iMsg);
            TInt ty = video ? a.iTl.iY + 20 + small->AscentInPixels() : cy - 4;
            Clipped(gc, small, iMsg, TPoint(Max(8, a.Center().iX - tw / 2), ty), a.Width() - 16);
            gc.DiscardFont();
        }
        if (!video && iPermille >= 0) {
            TInt x0 = a.iTl.iX + 40, x1 = a.iBr.iX - 40;
            gc.SetPenStyle(CGraphicsContext::ENullPen);
            gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
            gc.SetBrushColor(KTrack);
            gc.DrawRect(TRect(x0, cy + 14, x1, cy + 18));
            gc.SetBrushColor(KRed);
            gc.DrawRect(TRect(x0, cy + 14, x0 + (x1 - x0) * Min(iPermille, 1000) / 1000, cy + 18));
        }
    }
    if (!iLandscape) {
        // title, channel line, seek bar, buttons
        TInt x = 12, w = Size().iWidth - 24;
        TInt y = iVideoArea.iBr.iY + 14;
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.UseFont(big);
        gc.SetPenColor(KText);
        Clipped(gc, big, iTitle, TPoint(x, y + big->AscentInPixels()), w);
        gc.DiscardFont();
        gc.UseFont(small);
        gc.SetPenColor(KDim);
        y += big->HeightInPixels() + 10;
        Clipped(gc, small, iSub, TPoint(x, y + small->AscentInPixels()), w - 60);
        gc.DrawText(iQuality, TPoint(x + w - small->TextWidthInPixels(iQuality), y + small->AscentInPixels()));
        gc.DiscardFont();
        if (TotalMs() > 0) DrawSeek(gc);
        for (TInt i = 0; i < EBtnCount; i++) DrawButton(gc, i);
    } else if (iBars) {
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(KBar);
        gc.DrawRect(iTopBar);
        gc.DrawRect(iBottomBar);
        gc.UseFont(big);
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(KText);
        TInt tx = iBtn[EBtnBack].iBr.iX;
        Clipped(gc, big, iTitle, TPoint(tx, iTopBar.Center().iY + big->AscentInPixels() / 2),
                iBtn[EBtnMenu].iTl.iX - tx - 8);
        gc.DiscardFont();
        if (TotalMs() > 0) DrawSeek(gc);
        gc.UseFont(small);
        gc.SetPenColor(KDim);
        gc.DrawText(iQuality, TPoint(16, iBottomBar.iBr.iY - 18));
        gc.DiscardFont();
        for (TInt i = 0; i < EBtnCount; i++) DrawButton(gc, i);
    }
}
