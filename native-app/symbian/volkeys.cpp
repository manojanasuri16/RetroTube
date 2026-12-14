#include "volkeys.h"

CVolKeys::CVolKeys(MVolKeyObserver& aObs)
    : CActive(EPriorityStandard), iObs(aObs), iSel(NULL), iTarget(NULL),
      iSeen(0), iSeenTotal(0), iPresses(0), iPressesOld(0), iRestarts(0), iQn(0), iInCb(EFalse)
{
    CActiveScheduler::Add(this);
}

CVolKeys* CVolKeys::NewL(MVolKeyObserver& aObs)
{
    return new (ELeave) CVolKeys(aObs);
}

CVolKeys::~CVolKeys()
{
    Stop();
}

void CVolKeys::Stop()
{
    // closing the RemCon session completes a response still pending;
    // only then is Cancel() safe
    delete iSel;
    iSel = NULL;
    iTarget = NULL;
    iQn = 0;
    Cancel();
    iSeenTotal += iSeen; iSeen = 0;
    iPressesOld += iPresses; iPresses = 0;
}

void CVolKeys::ConstructL()
{
    iSel = CRemConInterfaceSelector::NewL();
    iTarget = CRemConCoreApiTarget::NewL(*iSel, *this);
    iSel->OpenTargetL();
}

TInt CVolKeys::Start()
{
    if (iInCb) return KErrNone;   // we are the target and just got a command: already registered
    Stop();                       // delete selector first, then Cancel (inside Stop)
    TRAPD(err, ConstructL());
    if (err != KErrNone) {
        delete iSel;
        iSel = NULL;
        iTarget = NULL;
        return err;
    }
    iRestarts++;
    return KErrNone;
}

// Every command must be answered, one response at a time: an unanswered
// command makes RemCon panic the client a few seconds later.
void CVolKeys::Reply(TRemConCoreApiOperationId aId)
{
    if (iQn < KQ) iQ[iQn++] = aId;
    if (!IsActive()) SendNext();
}

void CVolKeys::SendNext()
{
    if (iQn <= 0 || !iTarget) return;
    TRemConCoreApiOperationId id = iQ[0];
    for (TInt i = 1; i < iQn; i++) iQ[i - 1] = iQ[i];
    iQn--;
    iStatus = KRequestPending;
    switch (id) {
    case ERemConCoreApiVolumeUp:         iTarget->VolumeUpResponse(iStatus, KErrNone); break;
    case ERemConCoreApiPlay:             iTarget->PlayResponse(iStatus, KErrNone); break;
    case ERemConCoreApiPause:            iTarget->PauseResponse(iStatus, KErrNone); break;
    case ERemConCoreApiStop:             iTarget->StopResponse(iStatus, KErrNone); break;
    case ERemConCoreApiForward:          iTarget->ForwardResponse(iStatus, KErrNone); break;
    case ERemConCoreApiBackward:         iTarget->BackwardResponse(iStatus, KErrNone); break;
    case ERemConCoreApiFastForward:      iTarget->FastForwardResponse(iStatus, KErrNone); break;
    case ERemConCoreApiRewind:           iTarget->RewindResponse(iStatus, KErrNone); break;
    case ERemConCoreApiPausePlayFunction: iTarget->PausePlayFunctionResponse(iStatus, KErrNone); break;
    default:                             iTarget->VolumeDownResponse(iStatus, KErrNone); break;
    }
    SetActive();
}

void CVolKeys::RunL() { SendNext(); }

void CVolKeys::DoCancel()
{
    // after the session is gone a pending response is normally complete;
    // if not, complete it ourselves so Cancel() cannot hang
    if (iStatus == KRequestPending) {
        TRequestStatus* s = &iStatus;
        User::RequestComplete(s, KErrCancel);
    }
}

void CVolKeys::MrccatoPlay(TRemConCoreApiPlaybackSpeed, TRemConCoreApiButtonAction aAct)
{
    iInCb = ETrue;
    if (aAct != ERemConCoreApiButtonRelease) iObs.MediaKey(1);   // act on press/click only
    iInCb = EFalse;
    Reply(ERemConCoreApiPlay);
}

void CVolKeys::MrccatoCommand(TRemConCoreApiOperationId aId, TRemConCoreApiButtonAction aAct)
{
    TInt media = 0;
    switch (aId) {
    case ERemConCoreApiPause:             media = 2; break;
    case ERemConCoreApiStop:              media = 3; break;
    case ERemConCoreApiForward:           media = 4; break;
    case ERemConCoreApiBackward:          media = 5; break;
    case ERemConCoreApiPausePlayFunction: media = 6; break;
    case ERemConCoreApiFastForward:       media = 0; break;   // answered, ignored
    case ERemConCoreApiRewind:            media = 0; break;
    default: break;
    }
    if (aId == ERemConCoreApiFastForward || aId == ERemConCoreApiRewind || media) {
        iInCb = ETrue;
        if (media && aAct != ERemConCoreApiButtonRelease) iObs.MediaKey(media);
        iInCb = EFalse;
        Reply(aId);
        return;
    }
    if (aId != ERemConCoreApiVolumeUp && aId != ERemConCoreApiVolumeDown) return;
    iSeen++;
    if (aAct != ERemConCoreApiButtonRelease) {
        iPresses++;
        iInCb = ETrue;
        iObs.VolumeKey(aId == ERemConCoreApiVolumeUp ? 1 : -1);
        iInCb = EFalse;
    }
    Reply(aId);
}
