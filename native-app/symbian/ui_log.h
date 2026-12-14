// ui_log: E:\retroytmn_log.txt (C:\data\ when there is no card) + a microsecond clock.
#ifndef UI_LOG_H
#define UI_LOG_H
#include <e32base.h>

void UiLogOpen();
void UiLogClose();
void UiLog(TRefByValue<const TDesC> aFmt, ...);
// monotonic microseconds from the fast counter (wraps handled)
TInt64 UiNowUs();

// heartbeat / watchdog state (written by the UI thread, read by the watchdog thread)
extern volatile TInt gHbFrames;      // frames drawn
extern volatile TInt gHbIdle;        // background (CIdle) steps
extern volatile TInt gHbBeat;        // heartbeat ticks (the watchdog checks it moves)
extern const char* volatile gHbStage;// what the UI thread is doing (static string)
#define HB_STAGE(s) (gHbStage = (s))
// watchdog thread: logs "wd: ..." when the heartbeat stops for 3 s (UI thread blocked or busy
// inside one call). Start once; Stop at exit.
void UiWatchdogStart();
void UiWatchdogStop();
#endif
