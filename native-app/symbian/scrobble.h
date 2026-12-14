// scrobble.h: ListenBrainz scrobbling (port of pys60/scrobble.py). 'playing_now' when a song starts,
// a listen once half of the song or 4 minutes (the lesser) has played; listens wait in
// listens.txt and are re-sent later when offline. Token = CSettings::iLbToken.
// The UI/app calls Tick() about once a second (cheap) with the player's state.
#ifndef YT_SCROBBLE_H
#define YT_SCROBBLE_H
#include <e32base.h>
#include <f32file.h>
#include "adapters.h"
#include "queue.h"

class CScrobbler : public CBase, public MNetClient
{
public:
    static CScrobbler* NewL(CNetHub& aHub, RFs& aFs, CSettings& aSettings, const TDesC& aDir, const TDesC8& aVersion);
    ~CScrobbler();
    // aCur NULL = nothing playing. aPlaying: audible. aPosMs/aDurMs from the player (aDurMs 0 = unknown).
    void Tick(const TQItem* aCur, TBool aPlaying, TInt aPosMs, TInt aDurMs);
    TBool Enabled() const;
    TInt Pending() const { return iQueue.Count(); }
    const TDesC& Status() const { return iStatus; }
    void TokenChanged() { iBadToken.clear(); }       // call after the user edits the token
private:
    struct TListen { TInt iAt; TBuf<128> iArtist; TBuf<128> iTitle; TBuf<24> iId; TInt iDurMs; };
    CScrobbler(CNetHub& aHub, RFs& aFs, CSettings& aSet) : iHub(aHub), iFs(aFs), iSet(aSet) {}
    virtual void NetReply(TInt aTag, TInt aErr, TInt aHttp, const TDesC8& aBody);
    void NowPlaying(const TQItem& aItem);
    void AddListen(const TQItem& aItem, TInt aAt, TInt aDurMs);
    void Pump();
    void Send(const yt::Str& aKind, const yt::Str& aPayload, TInt aTag);
    yt::Str Meta(const TQItem& aItem, TInt aDurMs, const char* aKey, TInt aAt, TBool aWithTime);
    yt::Str ListenJson(const TListen& aL);
    void LoadL();
    void Save();
    CNetHub& iHub;
    RFs& iFs;
    CSettings& iSet;
    yt::Str iVersion, iBadToken;
    TFileName iFile;
    RArray<TListen> iQueue;
    TBuf<64> iStatus;
    TBuf<24> iVid;
    TInt iStarted, iPlayedMs, iLastPos, iSent, iBusy, iBatch, iWaitUntil;
    TBool iHaveLast;
    TInt iTagNext;
};
#endif
