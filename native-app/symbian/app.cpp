// app: see app.h
#include <eikstart.h>
#include <eikenv.h>
#include <eikbtgpc.h>
#include <avkon.hrh>
#include <aknutils.h>
#include "app.h"
#include "app.hrh"
#include "ui_view.h"
#include "ui_fakemodel.h"
#include "ui_thumbs.h"
#include "ui_log.h"
#include "real_model.h"

// CAknAppUiBase::EAknTouchCompatibleFlag of S60 5.0+ (not in the 3.2 SDK):
// without it Symbian^3/Belle may run the app in touch compatibility mode.
const TInt KAknTouchCompatibleFlag = 0x00800000;
_LIT(KNoThumbsFlag, "E:\\Data\\RetroYTMN\\nothumbs.txt");   // debug: no thumbnails at all

CApaDocument* CYtmApplication::CreateDocumentL() { return new (ELeave) CYtmDocument(*this); }
TUid CYtmApplication::AppDllUid() const { return KUidRetroYtmN; }
CEikAppUi* CYtmDocument::CreateAppUiL() { return new (ELeave) CYtmAppUi; }

void CYtmAppUi::ConstructL()
    {
    BaseConstructL(EAknEnableSkin | EAppOrientationPortrait | KAknTouchCompatibleFlag);
    UiLogOpen();
    TBuf<16> ver;
    ver.Copy(_L8(RYTMN_VERSION));
    UiLog(_L("RetroYTM native %S start"), &ver);
    UiLog(_L("boot: appui base constructed"));
    TRAPD(err, ConstructPartsL());
    if (err != KErrNone)
        {
        // a leave here ends the app: say where (the last boot line) and with what
        UiLog(_L("boot: FAILED %d (the stage above did not finish)"), err);
        User::Leave(err);
        }
    UiLog(_L("boot: appui constructed"));
    }

void CYtmAppUi::ConstructPartsL()
    {
    if (StatusPane()) StatusPane()->MakeVisible(EFalse);
    if (Cba()) Cba()->MakeVisible(EFalse);
    RFs& fs = iEikonEnv->FsSession();
    TEntry e;
    TBool fake = fs.Entry(KFakeUiFlag, e) == KErrNone;
    if (fake)
        {
        UiLog(_L("UI test mode (fake model), once: the next start is the real app"));
        fs.Delete(KFakeUiFlag);
        iModel = CUiFakeModel::NewL();
        iThumbSource = CUiStubThumbSource::NewL(fs);
        iView = CUiView::NewL(*iModel, iThumbSource, fs);
        iThumbSource->SetThumbs(&iView->Thumbs());
        }
    else
        {
        UiLog(_L("boot: model construct"));
        iReal = CRealModel::NewL(fs);
        UiLog(_L("boot: view construct"));
        iView = CUiView::NewL(*iReal, iReal, fs);
        iReal->SetThumbs(&iView->Thumbs());
        if (fs.Entry(KNoThumbsFlag, e) == KErrNone)
            {
            UiLog(_L("thumbs: disabled (nothumbs.txt)"));
            iView->Thumbs().SetDisabled(ETrue);
            }
        UiLog(_L("boot: model start"));
        iReal->StartL();
        }
    UiLog(_L("boot: add view to stack"));
    AddToStackL(iView);
    if (fake) iView->ShowBenchL();
    iFg = ETrue;
    iHb = CPeriodic::NewL(CActive::EPriorityStandard);
    iHb->Start(1000000, 1000000, TCallBack(HeartbeatCb, this));
    UiWatchdogStart();
    HB_STAGE("started");
    }

TInt CYtmAppUi::HeartbeatCb(TAny* aSelf)
    {
    static_cast<CYtmAppUi*>(aSelf)->Heartbeat();
    return 0;
    }

// hb: <frames> <pending net> <pending decodes> <stage> ... A heartbeat that stops = the UI
// thread is blocked (the watchdog thread then logs "wd: ... stuck"); idle/s far above 0 for
// long = background work that never ends.
void CYtmAppUi::Heartbeat()
    {
    gHbBeat++;
    iHbN++;
    if (iReal) iReal->NetIdleTick();
    if (iHbN % (iFg ? 10 : 30) != 0) return;   // log every 10 s (30 s in background): less card writes while music reads the card
    static TInt lastIdle = 0;
    TInt idle = gHbIdle - lastIdle;
    lastIdle = gHbIdle;
    TInt net = iReal ? iReal->NetPending() : 0;
    TInt dec = iView ? iView->Thumbs().PendingDecodes() : 0;
    TInt fetch = iView ? iView->Thumbs().Fetching() : 0;
    TBuf<40> st;
    st.Copy(TPtrC8((const TUint8*)gHbStage).Left(40));
    UiLog(_L("hb: %d %d %d %S idle %d thumbs fetching %d"), (TInt)gHbFrames, net, dec, &st, idle, fetch);
    }

CYtmAppUi::~CYtmAppUi()
    {
    delete iHb;
    UiWatchdogStop();
    if (iView) RemoveFromStack(iView);
    if (iReal) iReal->SetThumbs(NULL);   // the view owns the thumbs: do not call into them after it is gone
    delete iView;           // first: it unhooks itself from the model
    delete iThumbSource;
    delete iModel;
    delete iReal;
    UiLog(_L("exit (app ui destroyed)"));
    UiLogClose();
    }

void CYtmAppUi::HandleCommandL(TInt aCommand)
    {
    switch (aCommand)
        {
    case EEikCmdExit:
    case EAknSoftkeyExit:
    case EAknCmdExit:
        Exit();
        break;
    default:
        break;
        }
    }

void CYtmAppUi::HandleForegroundEventL(TBool aForeground)
    {
    CAknAppUi::HandleForegroundEventL(aForeground);
    UiLog(_L("foreground %d"), aForeground);
    iFg = aForeground;
    // music keeps playing in the background / with the screen off: only drawing pauses
    if (iReal) iReal->SetForeground(aForeground);
    if (aForeground && iView) iView->DrawNow();
    }

LOCAL_C CApaApplication* NewApplication() { return new CYtmApplication; }
GLDEF_C TInt E32Main() { return EikStart::RunApplication(NewApplication); }
