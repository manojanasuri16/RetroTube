// Async HTTPS client for the UI thread. Runs RetroTLS (BearSSL, TLS 1.2) on ONE
// worker thread with keep-alive + session resumption. Callbacks always arrive on
// the thread that called NewL (its active scheduler), never on the worker.
// Link: STATICLIBRARY rtlscore.lib bearssl.lib; LIBRARY euser efsrv esock insock commdb hal random.
// Capabilities: NetworkServices (+ LocalServices if the phone insists).
#ifndef YT_NET_H
#define YT_NET_H
#include <e32base.h>

// priorities: lower number = served first
const TInt KNetPrioUser = 0;      // user-initiated request
const TInt KNetPrioPlayback = 1;  // segment needed for the current track
const TInt KNetPrioPrefetch = 2;  // next-track prefetch (preempted by 0/1)
const TInt KNetPrioThumb = 3;     // thumbnails (preempted by 0/1)

const TInt KNetMaxMemBody = 0x800000;   // memory-mode body cap (8 MB; the signed-in Subscriptions answer is 2.3 MB), see SetMaxBody
const TInt KNetErrRangeIgnored = -1001; // GetToFile asked a Range but the server sent 200

struct TNetImpl;

class MNetObserver
{
public:
    // aErr: 0 = ok, else an RTLS code: -1 bad URL, -2 DNS, -3 connect, -4 TLS, -5 HTTP
    // (non-2xx, status in aHttp), -6 proto, -7 redirects, -8 io, -9 write/body too big,
    // -11 nomem, -12 timeout, -14 no network. aBody: memory-mode body (empty for
    // GetToFile); VALID ONLY DURING THE CALLBACK (copy it). Never called for cancelled ids.
    virtual void NetDone(TInt aId, TInt aErr, TInt aHttp, const TDesC8& aBody) = 0;
};

class CNet : public CActive
{
public:
    static CNet* NewL(MNetObserver& aObserver);
    ~CNet();

    // All return a request id > 0, or a negative Symbian error (KErrOverflow = queue full).
    // aHeaders: extra "Name: value" lines joined by "\r\n", no trailing CRLF (may be empty).
    TInt Get(const TDesC8& aUrl, const TDesC8& aHeaders, TInt aPrio);
    TInt Post(const TDesC8& aUrl, const TDesC8& aHeaders, const TDesC8& aBody, TInt aPrio);
    // Body to file (created/replaced, or appended if aAppend; on failure an appended
    // file is cut back to its old size, a replaced one deleted). aRangeFrom>0 adds
    // "Range: bytes=N-" (use with aAppend to resume / grow a segment cache file).
    TInt GetToFile(const TDesC8& aUrl, const TDesC8& aHeaders, const TDesC& aPath,
        TBool aAppend, TInt aPrio, TInt aRangeFrom = 0);
    // Small body to memory at thumbnail priority (shorthand for Get(url, KNullDesC8, KNetPrioThumb)).
    TInt GetThumb(const TDesC8& aUrl);

    // No callback will follow (queued: dropped; running: aborted).
    void Cancel(TInt aId);
    void CancelAll(TInt aMaxPrio);   // cancel every request with prio >= aMaxPrio (e.g. KNetPrioPrefetch)
    TInt Progress(TInt aId, TInt& aDone, TInt& aTotal);   // KErrNotFound if gone; total -1 unknown

    void SetIap(TInt aIap);              // 0 = phone default (may prompt); applies to later requests
    void SetMaxBody(TInt aBytes);        // memory-mode cap
    // valid inside NetDone for the request being delivered:
    TInt LastMs() const;                 // net time of the request (queue wait excluded)
    TBool LastReused() const;            // used the kept-alive connection
    // ETrue while the network could not be started (no IAP, start failed); then every request
    // fails at once with RTLS_E_NET (-14) and a new start is tried at most every 60 s.
    TBool Offline() const;
    void RetryNow();                     // forget the back-off (user tapped Retry)
    TInt Pending() const;                // requests queued / running / waiting for delivery
    // Close the kept-alive TLS socket and the RConnection when nothing is queued, so the Wi-Fi radio
    // can go idle (Wi-Fi traffic/scans make Bluetooth music stutter). The next request reconnects.
    void DropIdleConn();
private:
    CNet(MNetObserver& aObserver);
    void ConstructL();
    void RunL();
    void DoCancel();
    TInt Queue(const TDesC8& aUrl, const TDesC8& aHeaders, const TDesC8* aBody,
        const TDesC* aPath, TBool aAppend, TInt aPrio, TInt aRangeFrom);
    MNetObserver& iObserver;
    TNetImpl* iImpl;
};
#endif
