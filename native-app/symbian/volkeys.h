// volkeys.h: the volume rocker of the 808 (Belle). It is NOT a key event: it
// arrives through RemCon as a core API target command. The target must be
// RE-REGISTERED when playback starts (the system player registers a newer
// target that otherwise takes the keys): call Start() every time playback begins.
// Logic ported from retroytm/native/src/retrovol.cpp. Libs: remconcoreapi.lib
// remconinterfacebase.lib euser.lib.
#ifndef YT_VOLKEYS_H
#define YT_VOLKEYS_H
#include <e32base.h>
#include <remconcoreapitarget.h>
#include <remconcoreapitargetobserver.h>
#include <remconinterfaceselector.h>
#include <remconcoreapi.h>

class MVolKeyObserver
{
public:
    virtual void VolumeKey(TInt aDir) = 0;   // +1 up, -1 down; once per press/click (not release)
    // headset buttons / earbud taps (AVRCP): 1 play, 2 pause, 3 stop, 4 next, 5 previous, 6 play/pause toggle
    virtual void MediaKey(TInt /*aCmd*/) {}
};

class CVolKeys : public CActive, public MRemConCoreApiTargetObserver
{
public:
    static CVolKeys* NewL(MVolKeyObserver& aObs);
    ~CVolKeys();
    TInt Start();            // (re)register; KErrNone or a Symbian error. Safe to call repeatedly.
    void Stop();
    TInt Seen() const { return iSeenTotal + iSeen; }   // volume commands incl. releases
    TInt Presses() const { return iPresses + iPressesOld; } // commands counted as steps
    TInt Restarts() const { return iRestarts; }

private:
    CVolKeys(MVolKeyObserver& aObs);
    void ConstructL();
    void Reply(TRemConCoreApiOperationId aId);
    void RunL();
    void SendNext();
    void DoCancel();
    virtual void MrccatoCommand(TRemConCoreApiOperationId aId, TRemConCoreApiButtonAction aAct);
    virtual void MrccatoPlay(TRemConCoreApiPlaybackSpeed, TRemConCoreApiButtonAction aAct);
    virtual void MrccatoTuneFunction(TBool, TUint, TUint, TUint, TRemConCoreApiButtonAction) {}
    virtual void MrccatoSelectDiskFunction(TUint, TRemConCoreApiButtonAction) {}
    virtual void MrccatoSelectAvInputFunction(TUint8, TRemConCoreApiButtonAction) {}
    virtual void MrccatoSelectAudioInputFunction(TUint8, TRemConCoreApiButtonAction) {}

    MVolKeyObserver& iObs;
    CRemConInterfaceSelector* iSel;
    CRemConCoreApiTarget* iTarget;
    TInt iSeen, iSeenTotal, iPresses, iPressesOld, iRestarts;
    enum { KQ = 32 };
    TRemConCoreApiOperationId iQ[KQ];   // commands waiting for their response
    TInt iQn;
    TBool iInCb;   // inside an observer callback: Start() must not delete the selector we are called from
};
#endif
