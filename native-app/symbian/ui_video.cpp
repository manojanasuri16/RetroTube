// ui_video: see ui_video.h
#include <eikenv.h>
#include <eikappui.h>
#include <aknappui.h>
#include <gdi.h>
#include <akndef.h>
#include "ui_video.h"
#include "ui_gfx.h"
#include "log.h"

const TRgb KBg(0x000000);
const TRgb KPage(0x0f0f0f);         // the list's background (TRgb is 0xBBGGRR; grey reads the same)
const TRgb KBar(0x000000);
const TRgb KText(0xf1f1f1);
const TRgb KDim(0xaaaaaa);
const TRgb KRed(0x0000ff);          // TRgb is 0xBBGGRR: pure red
const TRgb KTrack(0x4d4d4d);
const TInt KTickUs = 500000;
const TInt KBarsTicks = 8;          // 4 s
const TInt64 KDoubleTapUs = 400000;
const TInt KJumpMs = 10000;
const TInt KMsgTicks = 6;           // 3 s
// portrait, under the picture: the seek line with the times, then a row of buttons
const TInt KInfoH = 38;
const TInt KBtnRowH = 58;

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
      iSeeking(EFalse), iSeekMs(0), iBaseMs(0), iTotalMs(0), iLastWin(ETrue), iStream(EFalse),
      iSeekY(0), iSeekX0(0), iSeekX1(0), iPanelTouch(EFalse), iLastTapT(0), iLastTapSide(0), iPanel(NULL),
      iMsgTicks(0), iCtl(NULL)
{
}

void CVideoScreen::SetPanel(MVideoPanel* aPanel)
{
    if (iPanel && iPanel != aPanel) iPanel->PanelAttach(NULL);
    iPanel = aPanel;
    EnsureCtl();
    if (iPanel && iShown) {
        iPanel->PanelAttach(this);
        iPanel->PanelResize(iPanelRect.Size());
    }
}

// the list repainted its bitmap: blit that part of the window now (a scroll frame)
void CVideoScreen::PanelRedraw()
{
    if (!iShown || iPanelRect.IsEmpty() || !IsReadyToDraw()) return;
    Window().Invalidate(iPanelRect);
    ActivateGc();
    Window().BeginRedraw(iPanelRect);
    Draw(iPanelRect);
    Window().EndRedraw();
    DeactivateGc();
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
    if (iPanel) iPanel->PanelAttach(NULL);
    if (iShown) iEikonEnv->EikAppUi()->RemoveFromStack(this);
    CloseVideo();
    delete iTick;
    delete iCtl;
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
    iBars = ETrue;
    iBarsTicks = KBarsTicks;
    Layout();
    if (iPanel) { iPanel->PanelAttach(this); iPanel->PanelResize(iPanelRect.Size()); }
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
    if (iPanel) iPanel->PanelAttach(NULL);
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
    iMsgTicks = KMsgTicks;          // with a video it shows in the control row for a few seconds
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
    // portrait: the controls under the picture; full screen: the picture alone while it plays
    iBars = !iLandscape || iState != EPlaying;
    iBarsTicks = KBarsTicks;
    SetExtentToWholeScreen();       // SizeChanged lays out and places the video
    if (iPanel && iShown) iPanel->PanelResize(iPanelRect.Size());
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
    iBarsTicks = KBarsTicks;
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
    iMsgTicks = KMsgTicks;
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
    EnsureCtl();
    PlaceVideo();
    if (iPanel && iShown) iPanel->PanelResize(iPanelRect.Size());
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
    TInt bw = 48;
    for (TInt i = 0; i < EBtnCount; i++) iBtn[i] = TRect();
    if (!iLandscape || w < h) {
        // portrait: the 16:9 picture on top, never covered. Under it, with room to breathe:
        // the red seek line with the time under its left end and the quality under its right,
        // then the buttons: close on the left, back 10 s / play / next in the middle, full
        // screen and the menu on the right. Then the list.
        TInt vh = w * 9 / 16;
        TInt by0 = vh + KInfoH, by1 = by0 + KBtnRowH;
        iVideoArea = TRect(0, 0, w, vh);
        iTopBar = TRect();
        iBottomBar = TRect(0, vh, w, by1);
        iSeekY = vh + 9;
        iSeekX0 = 14;
        iSeekX1 = w - 14;
        iSeek = TRect(0, vh, w, vh + 30);
        iPanelRect = TRect(0, by1, w, h);
        TInt cx = w / 2;
        iBtn[EBtnBack] = TRect(0, by0, 56, by1);
        iBtn[EBtnRew] = TRect(cx - 84, by0, cx - 34, by1);
        iBtn[EBtnPlay] = TRect(cx - 34, by0, cx + 34, by1);
        iBtn[EBtnNext] = TRect(cx + 34, by0, cx + 84, by1);
        iBtn[EBtnRotate] = TRect(w - 106, by0, w - 56, by1);
        iBtn[EBtnMenu] = TRect(w - 56, by0, w, by1);
    } else {
        // landscape (full screen): top bar with back, title, menu; bottom bar with the
        // seek bar over a row of play, next, the time and the exit full screen button
        iVideoArea = TRect(0, 0, w, h);
        iTopBar = TRect(0, 0, w, 48);
        iBottomBar = TRect(0, h - 76, w, h);
        iSeekY = h - 62;
        iSeekX0 = 16;
        iSeekX1 = w - 16;
        iSeek = TRect(16, h - 76, w - 16, h - 46);
        iPanelRect = TRect();
        iBtn[EBtnBack] = TRect(0, 0, 56, 48);
        iBtn[EBtnMenu] = TRect(w - 56, 0, w, 48);
        iBtn[EBtnPlay] = TRect(4, h - 46, 4 + bw, h);
        iBtn[EBtnNext] = TRect(4 + bw, h - 46, 4 + 2 * bw, h);
        iBtn[EBtnRotate] = TRect(w - 56, h - 46, w - 4, h);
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
        // full screen with the controls: the picture is clipped to the band between the strips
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
    if (!iLandscape) aOn = ETrue;                   // portrait: the row sits under the picture
    if (aOn == iBars) return;
    iBars = aOn;
    if (!aOn && iMsg.Length() && iState >= EReady && iState != EFailed) iMsg.Zero();
    PlaceVideo();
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
        if (iStream) iObs.VideoPosition(iBaseMs + iPosMs);
    }
    // a short message ("Volume 6", "+ 10 seconds") goes after a few seconds
    if (iMsgTicks > 0 && --iMsgTicks == 0 && iState >= EReady && iState != EFailed) {
        iMsg.Zero();
        DrawDeferred();
    }
    // full screen: the controls go again after a few seconds of play with no touch
    if (iLandscape && iBars && iState == EPlaying && !iSeeking && iDown == EBtnNone
        && iBarsTicks > 0 && --iBarsTicks == 0)
        ShowBars(EFalse);
    if (iState == EPlaying || iSeeking) DrawDeferred();
}

// ------------------------------------------------------------------ touch and keys
TInt CVideoScreen::HitButton(const TPoint& aPt) const
{
    TBool video = iVp && iState >= EReady && iState != EFailed;
    for (TInt i = 0; i < EBtnCount; i++) {
        if (iBtn[i].IsEmpty()) continue;
        // without a video only back and menu show; with one, all of them while the strips show
        if (video ? !iBars : (i != EBtnBack && i != EBtnMenu)) continue;
        TRect r(iBtn[i]);
        if (r.Contains(aPt)) return i;
    }
    return EBtnNone;
}

TBool CVideoScreen::HitSeek(const TPoint& aPt) const
{
    if (TotalMs() <= 0) return EFalse;
    if (iLandscape && !iBars) return EFalse;
    return iSeek.Contains(aPt);
}

TInt CVideoScreen::SeekMsAt(TInt aX) const
{
    TInt x = Max(iSeekX0, Min(iSeekX1, aX)) - iSeekX0;
    return (TInt)((TInt64)TotalMs() * x / Max(1, iSeekX1 - iSeekX0));
}

TBool CVideoScreen::InVideo(const TPoint& aPt) const
{
    return iVideoArea.Contains(aPt);
}

// a tap on the picture: the controls on / off; a second quick tap on the left or right
// third jumps 10 s (the controls stay)
void CVideoScreen::Tap(const TPoint& aPt)
{
    TInt64 now = 0;
    TTime t;
    t.UniversalTime();
    now = t.Int64();
    TInt w = iVideoArea.Width();
    TInt side = aPt.iX < w / 3 ? -1 : (aPt.iX >= w - w / 3 ? 1 : 0);
    TBool video = iVp && iState >= EReady && iState != EFailed;
    if (video && side != 0 && side == iLastTapSide && now - iLastTapT < KDoubleTapUs) {
        iLastTapT = 0;
        TInt to = Max(0, Min(TotalMs() > 0 ? TotalMs() - 500 : KMaxTInt, PositionMs() + side * KJumpMs));
        iMsg.Copy(side < 0 ? _L("- 10 seconds") : _L("+ 10 seconds"));
        iMsgTicks = KMsgTicks;
        SeekTo(to);
        if (iLandscape && !iBars) ShowBars(ETrue);    // full screen: the time and "+ 10 seconds" show
        iBarsTicks = KBarsTicks;
        DrawDeferred();
        return;
    }
    iLastTapT = now;
    iLastTapSide = side;
    if (!video || !iLandscape) return;  // portrait: the controls are always under the picture
    // full screen: a tap shows the controls over the picture and it keeps playing (the pause
    // button is on them); another tap while it plays hides them; paused, they stay
    if (!iBars) ShowBars(ETrue);
    else if (iState == EPlaying) ShowBars(EFalse);
    else iBarsTicks = KBarsTicks;
}

void CVideoScreen::HandlePointerEventL(const TPointerEvent& aEvent)
{
    TPoint pt = aEvent.iPosition;
    switch (aEvent.iType) {
    case TPointerEvent::EButton1Down:
        iPanelTouch = EFalse;
        iDown = HitButton(pt);
        if (iDown == EBtnNone && HitSeek(pt) && (iVp || iStream)) {
            iSeeking = ETrue;
            iSeekMs = SeekMsAt(pt.iX);
            if (!iBars) { iBars = ETrue; PlaceVideo(); }
        } else if (iDown == EBtnNone && !iPanelRect.IsEmpty() && iPanelRect.Contains(pt) && iPanel) {
            iPanelTouch = ETrue;
            iPanel->PanelPointer(0, pt - iPanelRect.iTl);
            return;
        }
        iBarsTicks = KBarsTicks;
        DrawDeferred();
        break;
    case TPointerEvent::EDrag:
        if (iPanelTouch) { if (iPanel) iPanel->PanelPointer(1, pt - iPanelRect.iTl); return; }
        if (iSeeking) { iSeekMs = SeekMsAt(pt.iX); DrawDeferred(); }
        break;
    case TPointerEvent::EButton1Up:
        if (iPanelTouch) {
            iPanelTouch = EFalse;
            if (iPanel) iPanel->PanelPointer(2, pt - iPanelRect.iTl);
            return;
        }
        if (iSeeking) {
            iSeeking = EFalse;
            iSeekMs = SeekMsAt(pt.iX);
            iBarsTicks = KBarsTicks;
            SeekTo(iSeekMs);
            DrawDeferred();
        } else if (iDown != EBtnNone) {
            TInt b = iDown;
            iDown = EBtnNone;
            iBarsTicks = KBarsTicks;
            DrawDeferred();
            if (HitButton(pt) == b) Press(b);
        } else if (InVideo(pt)) {
            Tap(pt);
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
    case EBtnBack:
        // in full screen the arrow leaves full screen, like the app
        if (iLandscape) SetLandscape(EFalse);
        else iObs.VideoBack();
        break;
    case EBtnPlay: TogglePlay(); break;
    case EBtnRew:
        if (HasVideo()) {
            iMsg.Copy(_L("- 10 seconds"));
            iMsgTicks = KMsgTicks;
            SeekTo(Max(0, PositionMs() - KJumpMs));
        }
        break;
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
        if (iLandscape) SetLandscape(EFalse);
        else iObs.VideoBack();
        break;
    case EKeyDevice3:
        TogglePlay();
        break;
    case EKeyLeftArrow:
        if (HasVideo()) SeekTo(Max(0, PositionMs() - KJumpMs));
        break;
    case EKeyRightArrow:
        if (HasVideo()) SeekTo(PositionMs() + KJumpMs);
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

// the red progress line; its dot only while the controls show or the finger drags it
void CVideoScreen::DrawSeek(CWindowGc& aGc) const
{
    TInt pos = iSeeking ? iSeekMs : iBaseMs + iPosMs;
    TInt dur = TotalMs();
    TInt y = iSeekY;
    TInt x0 = iSeekX0, x1 = iSeekX1;
    TInt xp = dur > 0 ? x0 + (TInt)((TInt64)(x1 - x0) * Max(0, Min(pos, dur)) / dur) : x0;
    TInt th = iLandscape ? 4 : 3;
    aGc.SetPenStyle(CGraphicsContext::ENullPen);
    aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    aGc.SetBrushColor(KTrack);
    aGc.DrawRect(TRect(x0, y, x1, y + th));
    aGc.SetBrushColor(KRed);
    if (xp > x0) aGc.DrawRect(TRect(x0, y, xp, y + th));
    if (iBars || iSeeking) {
        TInt r = iSeeking ? 9 : 6;
        TInt cy = y + th / 2;
        aGc.DrawEllipse(TRect(xp - r, cy - r, xp + r + 1, cy + r + 1));
    }
}

// "1:23 / 4:56" (the time in white, the length dimmer)
void CVideoScreen::DrawTime(CWindowGc& aGc, TInt aX, TInt aY) const
{
    if (TotalMs() <= 0) return;
    const CFont* f = iEikonEnv->AnnotationFont();
    TInt pos = iSeeking ? iSeekMs : iBaseMs + iPosMs;
    TBuf<20> a, b;
    Time(pos, a);
    Time(TotalMs(), b);
    b.Insert(0, _L(" / "));
    aGc.UseFont(f);
    aGc.SetBrushStyle(CGraphicsContext::ENullBrush);
    aGc.SetPenStyle(CGraphicsContext::ESolidPen);
    aGc.SetPenColor(KText);
    TInt ty = aY + f->AscentInPixels() / 2;
    aGc.DrawText(a, TPoint(aX, ty));
    aGc.SetPenColor(KDim);
    aGc.DrawText(b, TPoint(aX + f->TextWidthInPixels(a), ty));
    aGc.DiscardFont();
}

void CVideoScreen::DrawButton(CWindowGc& aGc, TInt aBtn) const
{
    const TRect& b = iBtn[aBtn];
    if (b.IsEmpty()) return;
    if (iDown == aBtn) {
        // the pressed look: a soft grey disc
        TInt d = Min(b.Width(), b.Height()) - 4;
        aGc.SetPenStyle(CGraphicsContext::ENullPen);
        aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        aGc.SetBrushColor(TRgb(0x3f3f3f));
        aGc.DrawEllipse(TRect(b.Center() - TPoint(d / 2, d / 2), TSize(d, d)));
    }
    TPoint c = b.Center();
    aGc.SetPenStyle(CGraphicsContext::ESolidPen);
    aGc.SetPenColor(KText);
    aGc.SetPenSize(TSize(2, 2));
    aGc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    aGc.SetBrushColor(KText);
    switch (aBtn) {
    case EBtnBack:
        if (iLandscape) {
            // a left arrow (leave full screen)
            aGc.DrawLine(c + TPoint(-9, 0), c + TPoint(9, 0));
            aGc.DrawLine(c + TPoint(-9, 0), c + TPoint(-2, -7));
            aGc.DrawLine(c + TPoint(-9, 0), c + TPoint(-2, 7));
        } else {
            // the chevron down (close the watch screen)
            aGc.SetPenSize(TSize(3, 3));
            aGc.DrawLine(c + TPoint(-9, -4), c + TPoint(0, 5));
            aGc.DrawLine(c + TPoint(0, 5), c + TPoint(9, -4));
        }
        break;
    case EBtnPlay:
        if (iState == EPlaying) {
            aGc.SetPenStyle(CGraphicsContext::ENullPen);
            aGc.DrawRect(TRect(c + TPoint(-7, -9), c + TPoint(-2, 10)));
            aGc.DrawRect(TRect(c + TPoint(3, -9), c + TPoint(8, 10)));
        } else {
            TPoint p[3] = { c + TPoint(-6, -10), c + TPoint(10, 0), c + TPoint(-6, 10) };
            aGc.SetPenSize(TSize(1, 1));
            aGc.DrawPolygon(p, 3);
        }
        break;
    case EBtnNext: {
        TPoint p[3] = { c + TPoint(-8, -9), c + TPoint(4, 0), c + TPoint(-8, 9) };
        aGc.SetPenSize(TSize(1, 1));
        aGc.DrawPolygon(p, 3);
        aGc.SetPenStyle(CGraphicsContext::ENullPen);
        aGc.DrawRect(TRect(c + TPoint(5, -9), c + TPoint(8, 10)));
        break;
    }
    case EBtnRotate: {
        // the full screen corners (out in portrait, in while full screen)
        TInt a = 9, l = 6;
        TInt k = iLandscape ? -1 : 1;
        for (TInt sx = -1; sx <= 1; sx += 2)
            for (TInt sy = -1; sy <= 1; sy += 2) {
                TPoint corner = c + TPoint(sx * a, sy * a);
                if (iLandscape) corner = c + TPoint(sx * 3, sy * 3);
                aGc.DrawLine(corner, corner + TPoint(-sx * l * k, 0));
                aGc.DrawLine(corner, corner + TPoint(0, -sy * l * k));
            }
        break;
    }
    case EBtnMenu: {
        aGc.SetPenStyle(CGraphicsContext::ENullPen);
        for (TInt i = -1; i <= 1; i++) aGc.DrawEllipse(TRect(c + TPoint(-2, i * 7 - 2), c + TPoint(3, i * 7 + 3)));
        break;
    }
    default:
        break;
    }
    aGc.SetPenSize(TSize(1, 1));
}

static void Clipped(CWindowGc& aGc, const CFont* aF, const TDesC& aText, TPoint aAt, TInt aWidth)
{
    if (aWidth <= 0) return;
    TInt n = aF->TextCount(aText, aWidth);
    if (n >= aText.Length()) { aGc.DrawText(aText, aAt); return; }
    TBuf<170> t(aText.Left(Max(0, n - 1)));
    t.Append(TChar(0x2026));
    aGc.DrawText(t, aAt);
}

void CVideoScreen::Draw(const TRect& aRect) const
{
    CWindowGc& gc = SystemGc();
    TRect all(Rect());
    TBool video = iVp && iState >= EReady && iState != EFailed;
    TBool bars = iBars || !video;
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    // the list under the video (portrait), painted by the UI
    TRect area(iVideoArea);
    if (!iPanelRect.IsEmpty()) {
        CFbsBitmap* pb = iPanel ? iPanel->PanelBitmap() : NULL;
        if (pb) gc.BitBlt(iPanelRect.iTl, pb, TRect(iPanelRect.Size()));
        else { gc.SetBrushColor(KPage); gc.DrawRect(iPanelRect); }
        gc.SetBrushColor(KPage);
        gc.DrawRect(TRect(0, iVideoArea.iBr.iY, all.iBr.iX, iPanelRect.iTl.iY));   // the control row
    }
    gc.SetBrushColor(KBg);
    if (!video) {
        gc.DrawRect(area);
        // the thumbnail while the video loads
        CFbsBitmap* poster = iPanel && !iLandscape ? iPanel->PanelPoster(area.Width()) : NULL;
        if (poster) gc.BitBlt(area.iTl, poster);
    } else {
        // black around the picture only: the player draws inside iVideoRect
        TRect v(iVideoRect);
        gc.DrawRect(TRect(area.iTl.iX, area.iTl.iY, area.iBr.iX, v.iTl.iY));
        gc.DrawRect(TRect(area.iTl.iX, v.iBr.iY, area.iBr.iX, area.iBr.iY));
        gc.DrawRect(TRect(area.iTl.iX, v.iTl.iY, v.iTl.iX, v.iBr.iY));
        gc.DrawRect(TRect(v.iBr.iX, v.iTl.iY, area.iBr.iX, v.iBr.iY));
    }
    const CFont* big = iEikonEnv->LegendFont();
    const CFont* small = iEikonEnv->AnnotationFont();
    // before the video exists (or an error): the message and the progress in the middle
    if (!video) {
        TInt cy = area.Center().iY;
        if (iMsg.Length()) {
            TInt tw = Min(small->TextWidthInPixels(iMsg), area.Width() - 32);
            gc.SetBrushColor(KBg);
            gc.DrawRect(TRect(area.Center().iX - tw / 2 - 10, cy - small->HeightInPixels() - 6,
                              area.Center().iX + tw / 2 + 10, cy + (iPermille >= 0 ? 24 : 8)));
            gc.UseFont(small);
            gc.SetBrushStyle(CGraphicsContext::ENullBrush);
            gc.SetPenStyle(CGraphicsContext::ESolidPen);
            gc.SetPenColor(iState == EFailed ? TRgb(0x8080ff) : KText);
            Clipped(gc, small, iMsg, TPoint(area.Center().iX - tw / 2, cy - 4), tw + 1);
            gc.DiscardFont();
        }
        if (iPermille >= 0) {
            TInt x0 = area.Center().iX - 90, x1 = area.Center().iX + 90;
            gc.SetPenStyle(CGraphicsContext::ENullPen);
            gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
            gc.SetBrushColor(KTrack);
            gc.DrawRect(TRect(x0, cy + 10, x1, cy + 13));
            gc.SetBrushColor(KRed);
            gc.DrawRect(TRect(x0, cy + 10, x0 + (x1 - x0) * Min(iPermille, 1000) / 1000, cy + 13));
        }
    }
    // the controls
    if (!iLandscape) {
        // portrait: painted off screen with the app's smooth painter, then copied
        if (iCtl && aRect.Intersects(iBottomBar)) {     // (a list scroll frame skips it)
            PaintCtl();
            gc.BitBlt(iBottomBar.iTl, iCtl->Bitmap());
        } else if (!iCtl) {
            gc.SetBrushColor(KPage);
            gc.DrawRect(iBottomBar);
        }
    } else if (bars) {
        // full screen with the controls (or no picture yet): the strips over the picture
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(KBar);
        if (video) {
            gc.DrawRect(iTopBar);
            gc.DrawRect(iBottomBar);
        }
        DrawButton(gc, EBtnBack);
        DrawButton(gc, EBtnMenu);
        // top strip text: a message, else the title; the quality on the right
        TInt tx = iBtn[EBtnBack].iBr.iX + 4;
        TInt qw = small->TextWidthInPixels(iQuality);
        TInt qx = iBtn[EBtnMenu].iTl.iX - qw - 4;
        TInt ty = iTopBar.Center().iY;
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        if (video && iMsg.Length()) {
            gc.UseFont(small);
            gc.SetPenColor(KText);
            Clipped(gc, small, iMsg, TPoint(tx, ty + small->AscentInPixels() / 2), qx - tx - 8);
            gc.DiscardFont();
        } else {
            gc.UseFont(big);
            gc.SetPenColor(KText);
            Clipped(gc, big, iTitle, TPoint(tx, ty + big->AscentInPixels() / 2), qx - tx - 8);
            gc.DiscardFont();
        }
        gc.UseFont(small);
        gc.SetPenColor(KDim);
        gc.DrawText(iQuality, TPoint(qx, ty + small->AscentInPixels() / 2));
        gc.DiscardFont();
        if (video) {
            DrawButton(gc, EBtnPlay);
            DrawButton(gc, EBtnNext);
            DrawButton(gc, EBtnRotate);
            DrawTime(gc, iBtn[EBtnNext].iBr.iX + 8, iBtn[EBtnPlay].Center().iY);
        }
    }
    // the progress line (full screen: with the bars; portrait: painted with the controls)
    if (TotalMs() > 0 && iLandscape && bars) DrawSeek(gc);
}

// ------------------------------------------------------------------ portrait controls
void CVideoScreen::EnsureCtl()
{
    CUiFonts* fonts = iPanel ? iPanel->PanelFonts() : NULL;
    TSize sz = iBottomBar.Size();
    if (iLandscape || !fonts || sz.iWidth <= 0 || sz.iHeight <= 0) return;   // kept for portrait
    if (iCtl && iCtl->Size() == sz) return;
    delete iCtl;
    iCtl = NULL;
    TRAPD(err, iCtl = CUiCanvas::NewL(sz, iPanel->PanelMode()));
    if (err != KErrNone) LogF("video: no memory for the controls (%d)", err);
}

void CVideoScreen::PaintCtlButton(TUiPainter& aP, TInt aBtn, TInt aOy) const
{
    TRect b(iBtn[aBtn]);
    if (b.IsEmpty()) return;
    b.Move(0, -aOy);
    TPoint c = b.Center();
    if (iDown == aBtn && aBtn != EBtnPlay) aP.Circle(c.iX, c.iY, 21, 0x3A3A3A);     // pressed
    switch (aBtn) {
    case EBtnBack: aP.Icon(EIcDown, c.iX, c.iY, 22, KUiFg); break;
    case EBtnRew: aP.Icon(EIcRewind, c.iX, c.iY, 22, KUiFg); break;
    case EBtnNext: aP.Icon(EIcNext, c.iX, c.iY, 22, KUiFg); break;
    case EBtnRotate: aP.Icon(EIcFull, c.iX, c.iY, 22, KUiFg); break;
    case EBtnMenu: aP.Icon(EIcMore, c.iX, c.iY, 20, KUiFg); break;
    case EBtnPlay: {
        // a big white disc with a dark play or pause mark, like the app's main button
        aP.Circle(c.iX, c.iY, 24, iDown == aBtn ? 0xC8C8C8 : 0xFFFFFF);
        if (iState == EPlaying) aP.Icon(EIcPause, c.iX, c.iY, 20, 0x0F0F0F);
        else aP.Icon(EIcPlay, c.iX + 2, c.iY, 22, 0x0F0F0F);
        break;
    }
    default: break;
    }
}

void CVideoScreen::PaintCtl() const
{
    CUiFonts* fonts = iPanel ? iPanel->PanelFonts() : NULL;
    if (!iCtl || !fonts) return;
    TSize sz = iCtl->Size();
    TInt oy = iBottomBar.iTl.iY;
    TUiPainter p(iCtl->Gc(), *fonts, sz.iWidth);
    p.Rect(0, 0, sz.iWidth, sz.iHeight, KUiBg);
    TBool video = iVp && iState >= EReady && iState != EFailed;
    // the seek line: grey track, red played part, a round red handle (bigger while dragged)
    TInt ty = iSeekY - oy;
    TInt x0 = iSeekX0, x1 = iSeekX1;
    TInt dur = TotalMs();
    TInt pos = iSeeking ? iSeekMs : iBaseMs + iPosMs;
    TInt xp = dur > 0 ? x0 + (TInt)((TInt64)(x1 - x0) * Max(0, Min(pos, dur)) / dur) : x0;
    p.RRect(x0, ty - 2, x1, ty + 2, 2, 0x3F3F3F);
    if (xp > x0 + 1) p.RRect(x0, ty - 2, xp, ty + 2, 2, 0xFF0000);
    if (video && dur > 0) p.Circle(xp, ty, iSeeking ? 9 : 6, 0xFF0000);
    // under it: the time on the left (or a short message), the quality on the right
    TInt fy = ty + 11;
    TInt qw = iQuality.Length() ? p.Width(iQuality, 12) : 0;
    if (qw) p.Text(x1 - qw, fy, iQuality, KUiSub, 12);
    TInt room = x1 - x0 - qw - 12;
    if (video && iMsg.Length()) p.TextFit(x0, fy, iMsg, KUiFg, 13, room, ETrue);
    else if (dur > 0) {
        TBuf<20> a, b;
        Time(pos, a);
        Time(dur, b);
        b.Insert(0, _L(" / "));
        TInt aw = p.Width(a, 13, ETrue);
        p.Text(x0, fy, a, KUiFg, 13, ETrue);
        p.Text(x0 + aw, fy - 0, b, KUiSub, 13);
    }
    // the buttons
    PaintCtlButton(p, EBtnBack, oy);
    PaintCtlButton(p, EBtnMenu, oy);
    if (video) {
        PaintCtlButton(p, EBtnRew, oy);
        PaintCtlButton(p, EBtnPlay, oy);
        PaintCtlButton(p, EBtnNext, oy);
        PaintCtlButton(p, EBtnRotate, oy);
    }
}
