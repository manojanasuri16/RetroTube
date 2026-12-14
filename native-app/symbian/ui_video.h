// ui_video: the video screen. A full-screen window-owning control above the main view,
// with CVideoPlayerUtility (MMF, mediaclientvideo.lib) drawing into its window.
//   portrait  (360x640): the video in the top 16:9 band, title, seek bar and buttons below.
//   landscape (640x360): the video fills the screen; a tap shows the top and bottom bars
//                        for 4 s (the video is clipped so the bars are not drawn over).
// The model (CRealModel) owns the job: it fetches the MP4 (CVideoFetch), shows progress
// here, then calls OpenL. Volume and media keys come from CPlayer's RemCon target
// (CPlayer::SetKeyTarget), re-registered by the model each time a video starts.
// Draw() only paints from member state: no player, file or network calls in it.
#ifndef RT_UI_VIDEO_H
#define RT_UI_VIDEO_H
#include <coecntrl.h>
#include <videoplayer.h>
#include "volkeys.h"

class MVideoScreenObserver
{
public:
    virtual void VideoBack() = 0;               // Back pressed: leave the screen
    virtual void VideoEnded() = 0;              // played to the end
    virtual void VideoNext() = 0;               // Next pressed
    virtual void VideoMenu() = 0;               // the "..." button (quality, listen, download...)
    virtual void VideoError(TInt aErr) = 0;     // the phone could not open or play the file
    virtual void VideoStarted() = 0;            // playback (re)started: re-register the keys
    virtual void VideoVolume(TInt aStep) = 0;   // 0..10, the model saves it
    // streaming: the window ended and more is coming / a seek outside the window / where it is
    virtual void VideoWindowEnded() = 0;
    virtual void VideoSeek(TInt aMs) = 0;       // a position in the whole video
    virtual void VideoPosition(TInt aMs) = 0;   // every half second while playing
};

class CVideoScreen : public CCoeControl, public MVideoPlayerUtilityObserver, public MVolKeyObserver
{
public:
    static CVideoScreen* NewL(MVideoScreenObserver& aObs);
    ~CVideoScreen();
    // shows the screen (portrait) with a title and the "getting the video" state
    void ShowL(const TDesC& aTitle, const TDesC& aSub);
    void Hide();                                // closes the player, back to portrait
    TBool Shown() const { return iShown; }
    void SetProgress(const TDesC& aText, TInt aPermille);    // aPermille < 0: no bar
    void SetMessage(const TDesC& aText);       // an error or note in the video area
    void SetQualityLabel(const TDesC& aText) { iQuality.Copy(aText.Left(iQuality.MaxLength())); DrawDeferred(); }
    // The next OpenL plays a window of a stream: it starts at aBaseMs of a video of aTotalMs;
    // aLast: the stream ends with it. A whole file: SetWindow(0, 0, ETrue, EFalse).
    void SetWindow(TInt aBaseMs, TInt aTotalMs, TBool aLast, TBool aStream);
    // opens and plays a local MP4 from aStartMs (inside the file)
    void OpenL(const TDesC& aPath, TInt aStartMs);
    void ShowLoading();                         // waiting for the next window
    void CloseVideo();
    TInt PositionMs() const { return iBaseMs + iPosMs; }     // in the whole video
    TBool HasVideo() const { return iState >= EReady; }
    TBool Playing() const { return iState == EPlaying; }
    void Pause();
    void Resume();
    void SetVolumeStep(TInt aStep);            // 0..10
    void SetLandscape(TBool aOn);
    TBool Landscape() const { return iLandscape; }
    // MVolKeyObserver
    void VolumeKey(TInt aDir);
    void MediaKey(TInt aCmd);
private:
    enum TState { EIdle = 0, EFetching, EOpening, EReady, EPlaying, EPaused, EEnded, EFailed };
    enum TButton { EBtnNone = -1, EBtnBack = 0, EBtnPlay, EBtnNext, EBtnRotate, EBtnMenu, EBtnCount };
    CVideoScreen(MVideoScreenObserver& aObs);
    void ConstructL();
    // CCoeControl
    void Draw(const TRect& aRect) const;
    void SizeChanged();
    void HandlePointerEventL(const TPointerEvent& aEvent);
    TKeyResponse OfferKeyEventL(const TKeyEvent& aKey, TEventCode aType);
    void HandleResourceChange(TInt aType);
    // MVideoPlayerUtilityObserver
    void MvpuoOpenComplete(TInt aError);
    void MvpuoPrepareComplete(TInt aError);
    void MvpuoFrameReady(CFbsBitmap& aFrame, TInt aError);
    void MvpuoPlayComplete(TInt aError);
    void MvpuoEvent(const TMMFEvent& aEvent);

    void Layout();
    void PlaceVideo();                          // display window + scale for the current layout
    void ShowBars(TBool aOn);
    TInt HitButton(const TPoint& aPt) const;
    TBool HitSeek(const TPoint& aPt) const;
    TInt SeekMsAt(TInt aX) const;
    void Press(TInt aBtn);
    void SeekTo(TInt aMs);
    void TogglePlay();
    void Fail(TInt aErr, const TDesC& aText);
    static TInt TickCb(TAny* aSelf);
    void Tick();
    void DrawButton(CWindowGc& aGc, TInt aBtn) const;
    void DrawSeek(CWindowGc& aGc) const;
    static void Time(TInt aMs, TDes& aOut);
    TInt TotalMs() const { return iTotalMs > 0 ? iTotalMs : iBaseMs + iDurMs; }

    MVideoScreenObserver& iObs;
    CVideoPlayerUtility* iVp;
    CPeriodic* iTick;                           // 500 ms: position, bar hiding
    TState iState;
    TBool iShown;
    TBool iLandscape;
    TBool iBars;                                // landscape: bars shown
    TInt iBarsTicks;                            // ticks left before they hide
    TFileName iPath;
    TInt iStartMs;
    TInt iPosMs, iDurMs;                        // inside the open file
    TInt iBaseMs, iTotalMs;                     // the file's start in the whole video, its length
    TBool iLastWin, iStream;
    TInt iVolStep;
    TSize iFrame;                               // video frame size (0 = unknown)
    TBuf<160> iTitle;
    TBuf<160> iSub;
    TBuf<120> iMsg;
    TBuf<16> iQuality;
    TInt iPermille;
    // layout
    TRect iVideoArea;                           // where the video may go
    TRect iVideoRect;                           // fitted, aspect kept
    TRect iTopBar, iBottomBar;                  // landscape bars
    TRect iSeek;                                // the seek bar's touch box
    TRect iBtn[EBtnCount];
    // touch
    TInt iDown;                                 // pressed button
    TBool iSeeking;
    TInt iSeekMs;
};
#endif
