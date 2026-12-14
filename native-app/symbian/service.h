// service.h: UI-agnostic application layer. The UI calls methods and observes results.
//   CService owns: net hub, YT session, stream/segment adapters (for CPlayer), settings, library,
//   local-music scan, thumbs, ListenBrainz scrobbler. It does NOT own CPlayer: the app builds
//   CPlayer::NewL(obs, fs, svc->DataDir(), &svc->Streams(), &svc->Segments()).
// Every request returns a request id (> 0). Results arrive on MServiceObserver (UI thread), carrying the
// request id; yt:: structs are valid only during the call (copy what you keep). A new request of the same
// "slot" supersedes the running one (its callbacks never arrive). Errors: ServiceError(req, kind, msg).
#ifndef YT_SERVICE_H
#define YT_SERVICE_H
#include <e32base.h>
#include <f32file.h>
#include "ytm.h"
#include "adapters.h"
#include "settings.h"
#include "localscan.h"
#include "thumbs.h"
#include "scrobble.h"
#include "queue.h"

enum TReqKind
{
    EReqHome = 1, EReqHomeMore, EReqExplore, EReqSearch, EReqSearchMore, EReqSuggest, EReqBrowse,
    EReqRelated, EReqNext, EReqLyrics, EReqLibrary, EReqAccount, EReqRate, EReqPlaylistAdd,
    EReqPlaylistCreate, EReqSession, EReqBrowseMore, EReqComments, EReqSubscribe
};

// RetroTube: playlists (FEplaylist_aggregation), Watch later (VLWL), channels (FEchannels),
// liked videos (VLLL), YouTube's own watch history (FEhistory). The music names stay so that
// RetroYTM's model code keeps compiling.
enum TLibraryKind { ELibPlaylists = 0, ELibAlbums, ELibArtists, ELibSongs, ELibHistoryYt };
enum TRating { ERateLike = 0, ERateDislike, ERateNone };

class MServiceObserver
{
public:
    virtual void SessionReady(TInt /*aReq*/, TInt /*aErr*/) {}
    // Home feed (aMore: continuation page, shelves only to append); Explore = explore+charts+moods merged
    virtual void HomeReady(TInt /*aReq*/, const yt::Home& /*aHome*/, TBool /*aMore*/) {}
    virtual void ExploreReady(TInt /*aReq*/, const yt::Vec<yt::Shelf>& /*aShelves*/) {}
    virtual void SearchReady(TInt /*aReq*/, const yt::Vec<yt::Item>& /*aItems*/, const yt::Str& /*aCont*/, TBool /*aMore*/) {}
    virtual void SuggestReady(TInt /*aReq*/, const yt::Vec<yt::Str>& /*aTexts*/) {}
    // album / artist / playlist (EReqBrowse) or the related tab of a song (EReqRelated)
    virtual void PageReady(TInt /*aReq*/, TReqKind /*aKind*/, const yt::Page& /*aPage*/) {}
    // next songs of a playlist page (BrowseMore); aCont / aNew: the page after it
    virtual void PageMoreReady(TInt /*aReq*/, const yt::Vec<yt::Item>& /*aItems*/, const yt::Str& /*aCont*/, TBool /*aNew*/) {}
    // queue for a song (radio / related songs) or for an album/playlist id (EReqNext)
    virtual void QueueReady(TInt /*aReq*/, const yt::Vec<yt::Item>& /*aItems*/) {}
    // aFound false: no lyrics anywhere (not an error)
    virtual void LyricsReady(TInt /*aReq*/, TBool /*aFound*/, const yt::Lyrics& /*aLyrics*/) {}
    virtual void LibraryReady(TInt /*aReq*/, TLibraryKind /*aKind*/, const yt::Vec<yt::Shelf>& /*aShelves*/, const yt::Str& /*aCont*/) {}
    virtual void AccountReady(TInt /*aReq*/, TBool /*aSignedIn*/, const yt::Account& /*aAccount*/) {}
    // aKind: EReqRate / EReqPlaylistAdd / EReqPlaylistCreate; aExtra = new playlist id for create
    virtual void ActionDone(TInt /*aReq*/, TReqKind /*aKind*/, TBool /*aOk*/, const yt::Str& /*aExtra*/) {}
    virtual void ServiceError(TInt aReq, TReqKind aKind, const TDesC& aMsg) = 0;
};

class CService : public CBase, public MNetClient, public MSessionWaiter, public MThumbObserver,
                 public MLocalScanObserver
{
public:
    // aDataDir e.g. KDataDirDefault. aObs is called for every result. aThumbObs may be NULL until SetThumbObserver.
    static CService* NewL(RFs& aFs, const TDesC& aDataDir, MServiceObserver& aObs, const TDesC8& aVersion);
    ~CService();

    // ---- parts
    IStreamSource& Streams() { return *iStreams; }
    ISegmentFetcher& Segments() { return *iSegments; }
    CSettings& Settings() { return *iSettings; }
    CLibrary& Library() { return *iLibrary; }
    CLocalScan& Local() { return *iLocal; }
    CThumbs& Thumbs() { return *iThumbs; }
    CScrobbler& Scrobbler() { return *iScrobbler; }
    CNetHub& Hub() { return *iHub; }
    // optional parts: NULL when they failed at startup (the app runs without them)
    TBool HasLocal() const { return iLocal != NULL; }
    TBool HasThumbs() const { return iThumbs != NULL; }
    TBool HasScrobbler() const { return iScrobbler != NULL; }
    CYtSession& Session() { return *iSession; }
    const TDesC& DataDir() const { return iDataDir; }
    void SetThumbObserver(MThumbObserver* aObs) { iThumbObs = aObs; }

    // ---- requests
    TInt EnsureSession();                                          // -> SessionReady
    TInt Home(const TDesC8& aChipParams = KNullDesC8);             // signed in: FEwhat_to_watch (chips ignored for now)             // chip params from yt::Home.chips[i].params
    TInt HomeMore(const yt::Str& aCont);
    TInt Explore();                                                // RetroTube: the Subscriptions feed
    TInt Search(const TDesC& aQuery, const char* aFilter = "");  // "" all, videos, channels (artists), playlists, today, week, short, long, new; stored in recents
    TInt SearchMore(const yt::Str& aCont);
    TInt Suggest(const TDesC& aText);
    TInt Browse(const TDesC8& aBrowseId, const TDesC8& aParams = KNullDesC8);   // album/artist/playlist/mood
    TInt BrowseMore(const yt::Str& aCont, TBool aNew);                       // playlist songs page 2.. (PageMoreReady)
    TInt Related(const TDesC8& aVideoId);                          // PageReady(EReqRelated)
    TInt Next(const TDesC8& aVideoId, const TDesC8& aPlaylistId = KNullDesC8);  // QueueReady: radio of a song, or a playlist's queue
    TInt Description(const TDesC8& aVideoId);                      // LyricsReady: the video's description lines
    TInt Comments(const TDesC8& aVideoId);                         // PageReady(EReqComments): first comments page
    TInt Library(TLibraryKind aKind);                              // needs sign-in (see TLibraryKind)
    TInt Rate(const TDesC8& aVideoId, TRating aRating);            // account like/dislike/none (no-op -> ServiceError when signed out)
    TInt Subscribe(const TDesC8& aChannelId, TBool aOn);           // ActionDone(EReqSubscribe)
    TInt AddToPlaylist(const TDesC8& aPlaylistId, const TDesC8& aVideoId);
    TInt CreatePlaylist(const TDesC& aTitle, const TDesC8& aVideoId);
    void Cancel(TInt aReq);
    void CancelAll();

    // ---- account
    TInt SignIn();                                                  // reads cookie.txt, checks the account -> AccountReady
    void SignOut();                                                 // forgets the cookie in memory and deletes cookie.txt
    TBool SignedIn() const { return yt::SignedIn(iSession->S()); }
    const yt::Account& Account() const { return iAccount; }

    // ---- local files / likes helpers
    void RescanLocal();                                             // async over Settings().iMusicDirs
    void ApplySettings();                                           // push iIap etc. to the net
    static void ToQItem(const yt::Item& aItem, TQItem& aOut);
    static void FromQItem(const TQItem& aItem, yt::Item& aOut);

private:
    struct TJob
    {
        TInt iReq, iKind, iStage, iLeft;
        TBool iWaiting;
        yt::Str iA, iB, iC;
        TInt iN;
        TBuf<4> iFilter;
        yt::Vec<yt::Shelf> iShelves;
        yt::Str iErr;
        TJob() : iReq(0), iKind(0), iStage(0), iLeft(0), iWaiting(ETrue), iN(0) {}
    };
    CService(RFs& aFs, MServiceObserver& aObs) : iFs(aFs), iObs(aObs), iNextReq(1), iThumbObs(NULL), iErrCb(NULL), iLastLikeStatus(0), iLastSubscribed(-1) {}
    static TInt ErrCb(TAny* aPtr);
    void ConstructL(const TDesC& aDataDir, const TDesC8& aVersion);
    virtual void NetReply(TInt aTag, TInt aErr, TInt aHttp, const TDesC8& aBody);
    virtual void SessionReady(TInt aErr);
    virtual void ThumbReady(const TDesC8& aUrl);
    virtual void ThumbFailed(const TDesC8& aUrl);
    virtual void ThumbDropped(const TDesC8& aUrl);
    virtual void LocalScanProgress(TInt aFound) {}
    virtual void LocalScanDone(TInt aErr) {}
    TJob* NewJob(TInt aKind);
    TInt Submit(TJob* aJob, TBool aSlot = ETrue);
    void SendJob(TJob* aJob);
    void SendPart(TJob* aJob, const yt::Request& aReq, TInt aPart);
    TJob* FindJob(TInt aReq);
    void Drop(TJob* aJob);
    void FailJob(TJob* aJob, TInt aErr, TInt aHttp);
    void Deliver(TJob* aJob, TInt aPart, const yt::Str& aBody);
    static TInt SlotOf(TInt aKind);
    static void ErrText(TInt aErr, TInt aHttp, TDes& aOut);
    RFs& iFs;
    MServiceObserver& iObs;
    TInt iNextReq;
    TFileName iDataDir;
    CNetHub* iHub;
    CYtSession* iSession;
    CStreamAdapter* iStreams;
    CSegmentAdapter* iSegments;
    CSettings* iSettings;
    CLibrary* iLibrary;
    CLocalScan* iLocal;
    CThumbs* iThumbs;
    CScrobbler* iScrobbler;
    MThumbObserver* iThumbObs;
    RPointerArray<TJob> iJobs;
    yt::Account iAccount;
    CAsyncCallBack* iErrCb;
public:
    // what the last watch page (Related) said about the account's rating of that video
    yt::Str iLastWatch, iLastLikes;
    // the watch page of iLastWatch (EReqNext): what the video screen shows under the video
    yt::Str iLastViews, iLastAge, iLastChannel, iLastChannelId, iLastChannelThumb, iLastSubs, iLastDesc;
    TInt iLastSubscribed;           // 1, 0, -1 unknown
    TInt iLastLikeStatus;
};
#endif
