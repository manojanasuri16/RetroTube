// adapters.h: glue between CNet, core/ytm+hls and the player interfaces (player_io.h).
//   CNetHub        one CNet shared by everyone; routes NetDone to the MNetClient that asked.
//   CYtSession     visitorData session (lazy fetch from music.youtube.com, cached 6 h, refreshed on failure)
//                  plus the player client chain and the signed-in cookie (yt::Session).
//   CStreamAdapter IStreamSource: song id -> HLS segment URLs (client chain, attempt = start client).
//   CSegmentAdapter ISegmentFetcher: GET a segment, strip ID3 (yt::FilterSegment), hand ADTS on.
// All callbacks run on the UI thread's active scheduler.
#ifndef YT_ADAPTERS_H
#define YT_ADAPTERS_H
#include <e32base.h>
#include "net.h"
#include "player_io.h"
#include "ytm.h"
#include "hls.h"
#include "settings.h"

class MNetClient
{
public:
    // aErr/aHttp as MNetObserver::NetDone. aBody valid only during the call.
    virtual void NetReply(TInt aTag, TInt aErr, TInt aHttp, const TDesC8& aBody) = 0;
};

class CNetHub : public CBase, public MNetObserver
{
public:
    static CNetHub* NewL();
    ~CNetHub();
    CNet& Net() { return *iNet; }
    // return the net request id (> 0) or a negative error. Request.headers is passed as is.
    TInt Get(MNetClient& aClient, TInt aTag, const yt::Str& aUrl, const yt::Str& aHeaders, TInt aPrio);
    TInt Post(MNetClient& aClient, TInt aTag, const yt::Str& aUrl, const yt::Str& aHeaders,
              const yt::Str& aBody, TInt aPrio);
    TInt Send(MNetClient& aClient, TInt aTag, const yt::Request& aReq, TInt aPrio);   // GET if body empty
    TInt Thumb(MNetClient& aClient, TInt aTag, const TDesC8& aUrl);
    // body to a file (CNet::GetToFile); the reply's body is empty
    TInt GetToFile(MNetClient& aClient, TInt aTag, const yt::Str& aUrl, const yt::Str& aHeaders,
                   const TDesC& aPath, TBool aAppend, TInt aPrio);
    void CancelTag(MNetClient& aClient, TInt aTag);       // no reply follows
    void CancelClient(MNetClient& aClient);
    virtual void NetDone(TInt aId, TInt aErr, TInt aHttp, const TDesC8& aBody);
private:
    struct TEntry { TInt iId; MNetClient* iClient; TInt iTag; };
    CNetHub() {}
    TInt Add(TInt aId, MNetClient& aClient, TInt aTag);
    CNet* iNet;
    RArray<TEntry> iEntries;
};

class MSessionWaiter
{
public:
    // aErr != 0: fetching failed (continue anyway; requests then go out without visitorData)
    virtual void SessionReady(TInt aErr) = 0;
};

class CYtSession : public CBase, public MNetClient
{
public:
    static CYtSession* NewL(CNetHub& aHub, CSettings& aSettings);
    ~CYtSession();
    yt::Session& S() { return iSession; }
    const yt::Vec<yt::Client>& Clients() const { return iClients; }
    TBool Have() const;                        // fresh visitorData present
    TBool Young() const;                       // fetched in the last 10 minutes
    // Calls aWaiter.SessionReady once there is a session; synchronously when it is already there.
    void Ensure(MSessionWaiter& aWaiter);
    void Reset();                              // forget visitorData (stale)
    void Forget(MSessionWaiter& aWaiter);      // drop a waiter (it is being deleted)
    void SetCookie(const yt::Str& aCookie) { iSession.cookie = aCookie; }
    static TInt UnixNow();
private:
    CYtSession(CNetHub& aHub, CSettings& aSet) : iHub(aHub), iSet(aSet), iAt(0), iBusy(EFalse) {}
    virtual void NetReply(TInt aTag, TInt aErr, TInt aHttp, const TDesC8& aBody);
    void Finish(TInt aErr);
    CNetHub& iHub;
    CSettings& iSet;
    yt::Session iSession;
    yt::Vec<yt::Client> iClients;
    TInt iAt;
    TBool iBusy;
    RPointerArray<MSessionWaiter> iWaiters;
};

class CStreamAdapter : public CBase, public IStreamSource, public MNetClient, public MSessionWaiter
{
public:
    static CStreamAdapter* NewL(CNetHub& aHub, CYtSession& aSession);
    ~CStreamAdapter();
    virtual TInt Resolve(const TDesC8& aVideoId, TInt aTag, TInt aAttempt, MResolveObserver& aObs);
    virtual void CancelResolve(TInt aTag);
    const yt::Str& StreamUa() const { return iUa; }     // UA of the client that resolved last
    // optional: one line per step ("player client X", ...)
private:
    enum { EStPlayer = 0, EStMaster, EStMedia };
    struct TJob
    {
        TInt iTag, iStage, iClient, iStartClient;
        TBool iSessionRetried, iWaiting;
        yt::Str iVid, iMasterGroupTrack, iMediaUrl;
        yt::PlayerInfo iInfo;
        MResolveObserver* iObs;
        TJob() : iTag(0), iStage(0), iClient(0), iStartClient(0), iSessionRetried(EFalse), iWaiting(ETrue), iObs(NULL) {}
    };
    CStreamAdapter(CNetHub& aHub, CYtSession& aSess) : iHub(aHub), iSess(aSess), iCb(NULL) {}
    static TInt FailCb(TAny* aPtr);
    virtual void NetReply(TInt aTag, TInt aErr, TInt aHttp, const TDesC8& aBody);
    virtual void SessionReady(TInt aErr);
    TJob* Find(TInt aTag);
    void Remove(TJob* aJ);
    void SendPlayer(TJob* aJ);
    void NextClient(TJob* aJ, const char* aWhy);
    void Fail(TJob* aJ, TInt aErr);
    void Succeed(TJob* aJ, const yt::Playlist& aPl, const yt::Str& aMediaUrl);
    CNetHub& iHub;
    CYtSession& iSess;
    CAsyncCallBack* iCb;
    yt::Str iUa;
    RPointerArray<TJob> iJobs;
};

class CSegmentAdapter : public CBase, public ISegmentFetcher, public MNetClient
{
public:
    static CSegmentAdapter* NewL(CNetHub& aHub, CStreamAdapter& aStreams);
    ~CSegmentAdapter();
    virtual TInt FetchSegment(const TDesC8& aUrl, TInt aTag, TInt aPrio, MSegmentObserver& aObs);
    virtual void Cancel(TInt aTag);
private:
    struct TSeg { TInt iTag; MSegmentObserver* iObs; };
    CSegmentAdapter(CNetHub& aHub, CStreamAdapter& aS) : iHub(aHub), iStreams(aS) {}
    virtual void NetReply(TInt aTag, TInt aErr, TInt aHttp, const TDesC8& aBody);
    CNetHub& iHub;
    CStreamAdapter& iStreams;
    RArray<TSeg> iSegs;
};
#endif
