// app: Avkon application shell for RetroTube (from RetroYTM native) (UID 0xE7A3D509).
// Full screen (no status pane, no softkeys), portrait, touch compatible.
// Runs on CRealModel (service + player); with the UI test flag file it runs on
// CUiFakeModel + the stub thumbnails and opens the scroll test.
#ifndef APP_H
#define APP_H
#include <aknapp.h>
#include <akndoc.h>
#include <aknappui.h>

const TUid KUidRetroYtmN = { 0xE7A3D509 };
class CUiView;
class CUiFakeModel;
class CUiStubThumbSource;
class CRealModel;

class CYtmApplication : public CAknApplication
    {
private:
    CApaDocument* CreateDocumentL();
    TUid AppDllUid() const;
    };

class CYtmDocument : public CAknDocument
    {
public:
    CYtmDocument(CEikApplication& aApp) : CAknDocument(aApp) {}
private:
    CEikAppUi* CreateAppUiL();
    };

class CYtmAppUi : public CAknAppUi
    {
public:
    void ConstructL();
    void ConstructPartsL();
    ~CYtmAppUi();
private:
    void HandleCommandL(TInt aCommand);
    void HandleForegroundEventL(TBool aForeground);
    static TInt HeartbeatCb(TAny* aSelf);
    void Heartbeat();
    CPeriodic* iHb;                 // 1 s: "hb:" log line + watchdog beat
    TInt iHbN;
    TBool iFg;
    CRealModel* iReal;              // the app (default)
    CUiFakeModel* iModel;           // UI test mode (flag file, see real_model.h)
    CUiStubThumbSource* iThumbSource;
    CUiView* iView;
    };
#endif
