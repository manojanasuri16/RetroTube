// real_model: the MUiModel the app runs on. It ties the UI (ui_*) to the
// service layer (CService: YouTube Music, settings, library, local music,
// thumbnails, scrobbling) and the player (CPlayer). Behaviour follows
// pys60/appcore.py: radio for single songs, list play inside lists, autoplay,
// lyrics/related on demand, likes (phone + account), menus as list popups.
// Also the UI's thumbnail source (CService::Thumbs disk cache -> CUiThumbs).
#ifndef REAL_MODEL_H
#define REAL_MODEL_H
#include <e32base.h>
#include <f32file.h>
#include <badesca.h>
#include "ui_model.h"
#include "service.h"
#include "player.h"
#include "vfetch.h"
#include "ui_video.h"

class CUiThumbs;

// flag file: present = the next start runs CUiFakeModel + the scroll test once (UI test mode)
_LIT(KFakeUiFlag, "E:\\Data\\RetroTube\\fakeui.txt");
// a detail page whose item id is "CM:<video id>" shows that video's comments
_LIT8(KCommentsPrefix, "CM:");

class CRealModel;
// the download job's observer (the watch job uses CRealModel itself)
class TVideoDlObserver : public MVideoFetchObserver
    {
public:
    TVideoDlObserver() : iModel(NULL) {}
    void FetchProgress(TInt aStage, TInt aPermille);
    void FetchDone(TInt aErr, const TDesC& aPath, const TDesC& aMsg);
    CRealModel* iModel;
    };

class CRealModel : public CBase, public MUiModel, public MServiceObserver, public MPlayerObserver,
                   public MLocalScanObserver, public MThumbObserver, public MUiThumbSource,
                   public IExportTagger, public MVideoFetchObserver, public MVideoScreenObserver
    {
    friend class TVideoDlObserver;
public:
    static CRealModel* NewL(RFs& aFs);
    ~CRealModel();
    void SetThumbs(CUiThumbs* aThumbs) { iUiThumbs = aThumbs; }
    void StartL();                                  // after the view exists
    void SetForeground(TBool aFg);

    // ---- MUiModel
    void SetObserver(MUiModelObserver* aObs) { iObs = aObs; }
    TInt Feed(TInt aFeed, const RPointerArray<CUiShelf>*& aShelves);
    void Request(TInt aFeed, const CUiItem* aItem, const TDesC& aQuery, TInt aFilter);
    const TDesC& FeedError(TInt aFeed);
    const CUiItem* Current() { return iCurrent; }
    TInt PlayState();
    TInt PositionMs() { return iPlayer->PositionMs(); }
    TInt DurationMs() { return iPlayer->DurationMs(); }
    TInt AvailableMs() { return iPlayer->AvailableMs(); }
    TInt BufferingPercent() { return iPlayer->BufferPercent(); }
    TBool Shuffle() { return iPlayer->Queue().Shuffle(); }
    TInt Repeat() { return iPlayer->Queue().Repeat(); }
    TInt VolumePermille() { return iPlayer->Volume() * 100; }
    TInt Queue(const RPointerArray<CUiItem>*& aItems) { aItems = &iQueue; return iPlayer->Queue().Index(); }
    TInt Lyrics(const CUiLyrics*& aLyrics);
    TBool Liked(const CUiItem& aItem);
    void PlayItemsL(const RPointerArray<CUiItem>& aItems, TInt aIndex, TBool aShuffle);
    void Command(TInt aCmd, const CUiItem* aItem, TInt aArg);
    TInt Setting(TInt aKey);
    void SetSetting(TInt aKey, TInt aValue);
    void SetHost(MUiHost* aHost);
    TBool RowsL(TInt aPage, RPointerArray<CUiRow>& aRows);
    TBool UiAction(TInt aAct, TInt aArg, const CUiItem* aItem);
    TInt Strings(TInt aWhich, const RPointerArray<HBufC>*& aOut);
    TBool CanMore(TInt aFeed);
    void More(TInt aFeed);
    TBool MoreBusy(TInt aFeed);
    TInt DownloadMark(const CUiItem& aItem);
    void Bulk(TInt aOp, const RPointerArray<CUiItem>& aItems);

    // ---- MUiThumbSource
    void FetchThumb(const TDesC8& aUrl);
    TInt NetPending();                  // heartbeat
    void NetIdleTick();                 // once a second: close the idle connection while music plays (radio coexistence)

private:
    void WentOffline();
    void SaveResume();
    void RestoreResume();
    CRealModel(RFs& aFs);
    void ConstructL();

    // MServiceObserver
    void HomeReady(TInt aReq, const yt::Home& aHome, TBool aMore);
    void ExploreReady(TInt aReq, const yt::Vec<yt::Shelf>& aShelves);
    void SearchReady(TInt aReq, const yt::Vec<yt::Item>& aItems, const yt::Str& aCont, TBool aMore);
    void SuggestReady(TInt aReq, const yt::Vec<yt::Str>& aTexts);
    void PageReady(TInt aReq, TReqKind aKind, const yt::Page& aPage);
    void PageMoreReady(TInt aReq, const yt::Vec<yt::Item>& aItems, const yt::Str& aCont, TBool aNew);
    void QueueReady(TInt aReq, const yt::Vec<yt::Item>& aItems);
    void LyricsReady(TInt aReq, TBool aFound, const yt::Lyrics& aLyrics);
    void LibraryReady(TInt aReq, TLibraryKind aKind, const yt::Vec<yt::Shelf>& aShelves, const yt::Str& aCont);
    void AccountReady(TInt aReq, TBool aSignedIn, const yt::Account& aAccount);
    void ActionDone(TInt aReq, TReqKind aKind, TBool aOk, const yt::Str& aExtra);
    void ServiceError(TInt aReq, TReqKind aKind, const TDesC& aMsg);
    // MPlayerObserver
    void PlayerStateChanged(TPlayerState aState);
    void PlayerPosition(TInt aPosMs, TInt aDurMs, TInt aAvailMs);
    void PlayerTrackEnded(const TQItem& aItem);
    void PlayerError(TInt aCode, const TDesC& aMsg);
    void PlayerTrackChanged(TInt aIndex, const TQItem& aItem);
    void PlayerChanged();
    void PlayerVolumeChanged(TInt aStep);
    void PlayerNeedMore(const TQItem& aLast);
    void PlayerSleepFired();
    // MLocalScanObserver
    void LocalScanDone(TInt aErr);
    // MThumbObserver
    void ThumbReady(const TDesC8& aUrl);
    void ThumbFailed(const TDesC8& aUrl);
    void ThumbDropped(const TDesC8& aUrl);
    // IExportTagger
    void FileName(const TDesC& aTitle, const TDesC& aArtist, const TDesC& aAlbum, TDes& aOut);
    HBufC8* Id3HeaderL(const TDesC& aTitle, const TDesC& aArtist, const TDesC& aAlbum);

    // MVideoFetchObserver (watching)
    void FetchProgress(TInt aStage, TInt aPermille);
    void FetchDone(TInt aErr, const TDesC& aPath, const TDesC& aMsg);
    void FetchWindow(const TDesC& aPath, TInt aStartMs, TInt aOffsetMs, TInt aTotalMs, TBool aLast);
    // MVideoScreenObserver
    void VideoBack();
    void VideoEnded();
    void VideoNext();
    void VideoMenu();
    void VideoError(TInt aErr);
    void VideoStarted();
    void VideoVolume(TInt aStep);
    void VideoWindowEnded();
    void VideoSeek(TInt aMs);
    void VideoPosition(TInt aMs);
    // video (real_model_video.cpp)
    void PlayVideoL(const RPointerArray<CUiItem>& aItems, TInt aIndex);
    void WatchL(const CUiItem& aItem, TInt aStartMs);
    void WatchOneL(const CUiItem& aItem, TInt aStartMs);
    void LeaveVideo();
    void VideoItemMenuL(const CUiItem& aItem);
    void VideoMenuL();
    void QualityMenuL();
    void ListenL(const CUiItem& aItem);
    void DownloadVideo(const CUiItem& aItem);
    void DlProgress(TInt aStage, TInt aPermille);
    void DlDone(TInt aErr, const TDesC& aPath, const TDesC& aMsg);
    void StartNextDownload();
    void OpenCommentsL(const CUiItem& aItem);
    void RateVideo(const CUiItem& aItem, TInt aRating);
    void SetVideoNextL(const yt::Vec<yt::Item>& aItems);
    // the list under the video (CUiWatch): fill it from the watch page and tell the view
    void WatchInfoL(TBool aNewVideo);
    void WatchInfo() { TRAP_IGNORE(WatchInfoL(EFalse)); }
    void ShowCommentsL();           // open the comments under the video (loads them once)
    void CloseComments();
    void CommentsReadyL(const yt::Page& aPage);
    TBool CommentsForVideo() const;
    void WatchBtnL(TInt aBtn);
    void WatchOpenL(TInt aK);
    void SubscribeDone(TBool aOk);
    void VideoSleepTick();
    TBool VideoSaved(const CUiItem& aItem);
    void VideosListL();
    void NoteDownloadL(const CUiItem& aItem);

    // glue
    CUiItem* ItemL(const yt::Item& aItem, const yt::Str* aThumb = NULL);
    CUiItem* ItemL(const TQItem& aItem);
    void ToQ(const CUiItem& aItem, TQItem& aOut);
    void ShelvesL(const yt::Vec<yt::Shelf>& aIn, RPointerArray<CUiShelf>& aOut, const yt::Str* aThumb);
    void SetFeed(TInt aFeed, RPointerArray<CUiShelf>& aNew, TInt aState);   // takes the shelves
    void SetFeedError(TInt aFeed, const TDesC& aPrefix, const TDesC& aMsg);
    void Busy(TInt aFeed, TInt aReq);
    void Notify(TInt aWhat, TInt aFeed = -1);
    void Toast(const TDesC& aText);
    void SyncPlayer(TBool aForce);
    void ReloadRoots();
    void LoadHome();
    void ThumbPump();
    static TInt ThumbCb(TAny* aSelf);
    static TInt DeferCb(TAny* aSelf);
    void ScrobbleTick();

    // actions
    void PlayRadioL(const CUiItem& aItem);
    void PlayPlaylist(const CUiItem& aItem);
    void ToggleLike(const CUiItem& aItem);
    void Dislike(const CUiItem& aItem);
    void ItemMenuL(const CUiItem& aItem);
    void QueueMenuL(TInt aIndex);
    void PlayerMenuL();
    void AppMenuL();
    void AddToPlaylistL(const CUiItem& aItem);
    void BulkL(TInt aOp, const RPointerArray<CUiItem>& aItems);
    void ChoosePlaylistL();
    void ToggleDownload(const CUiItem& aItem);
    void DlLabel(const CUiItem& aItem, TDes& aOut);
    void SleepMenuL();
    void LibraryL(TInt aArg);
    void YtLibrary(TLibraryKind aKind);
    void OpenListL(TInt aKey, TBool aReplace);
    void LocalHubL(RPointerArray<CUiItem>& aItems);
    void LocalSelL(RPointerArray<CUiItem>& aItems, TDes& aTitle);
    void LocalOpenL(const CUiItem& aItem);
    CUiItem* LocRowL(TInt aKind, const char* aId, const TDesC& aTitle, const TDesC& aSub, const char* aThumb, TUint32 aColor);
    HBufC8* iLocalSel;                 // the hub row whose list is open
    void SettingL(TInt aArg);
    void MusicDirsL();
    void DownloadDirL();
    TBool PickFolderL(const TDesC& aTitle, const TDesC& aStart, TDes& aOut);
    void AccessPointL();
    void SignIn(TBool aQuiet);
    void SignOutL();
    void LocalSub(TDes& aOut);
    void DirsSub(TDes& aOut);
    void SleepSub(TDes& aOut);
    TInt Choose(const TDesC& aTitle, const MDesCArray& aOptions);
    TBool QueryText(const TDesC& aPrompt, TDes& aText);

    RFs& iFs;
    CService* iSvc;
    CPlayer* iPlayer;
    MUiModelObserver* iObs;
    MUiHost* iHost;
    CUiThumbs* iUiThumbs;
    TBool iFg;
    TBool iStarted;
    TBool iHomeWaiting;             // the view asked for Home before the start (sign-in) ran
    TInt iHomeRetryIn;              // seconds before Home is tried again by itself (0 = not)
    TInt iHomeRetries;
    TBool iOfflineSwitched;             // showed the phone's music once this session

    // feeds
    RPointerArray<CUiShelf> iShelves[EFeedCount];
    TInt iState[EFeedCount];
    TInt iReq[EFeedCount];
    HBufC* iErr[EFeedCount];
    yt::Str iHomeCont, iSearchCont;
    TInt iMoreReq;                  // home / search next page in flight (0 none)
    RPointerArray<HBufC8> iChipParams;
    RPointerArray<HBufC> iChipNames;
    TInt iChip;                     // selected home chip, -1 none
    HBufC* iQuery;
    TInt iFilter;
    TInt iSuggestReq;
    RPointerArray<HBufC> iSuggest;
    HBufC8* iDetailId;
    yt::Str iDetailCont;            // next page of the detail page's song list ("" none)
    TBool iDetailContNew;
    TInt iDetailMoreReq;
    TBuf<24> iRelatedFor;

    // player mirror
    CUiItem* iCurrent;
    RPointerArray<CUiItem> iQueue;
    CUiLyrics* iLyrics;
    TInt iLyricsState;
    TInt iLyricsReq;
    TBuf<24> iLyricsFor;
    TInt iLastSec;
    TInt iScrobbleSec;
    TTime iSleepEnd;                // sleep timer display (0 = off)
    TBool iSleepAtEnd;

    // requests
    enum { ENextRadio = 0, ENextAppend, ENextPlay, ENextVideo };
    TInt iNextReq, iNextMode;
    TBuf<24> iNextFor;
    TInt iLibReq;
    TBool iLibChoose;               // library answer feeds the add-to-playlist chooser
    TInt iAccountReq;
    TBool iAuthQuiet;
    TBool iScanLoud;
    yt::Vec<yt::Item> iYtPlaylists;
    TBool iHavePlaylists;
    HBufC8* iAddVid;                // song(s) waiting for the playlist chooser (ids joined with ',')
    TInt iAddCount;
    CAsyncCallBack* iDefer;

    // video
    CVideoFetch* iWatch;            // the video being watched (cache folder)
    CVideoFetch* iDl;               // downloads, one at a time (F:\YT\)
    TVideoDlObserver iDlObs;
    CVideoScreen* iVideo;
    CUiItem* iVideoItem;            // what the screen shows
    CUiWatchInfo* iWatchInfo;       // what the list under the video shows (the view reads it)
    RPointerArray<CUiItem> iVideoNext;   // up next (the list it came from, or its related videos)
    RPointerArray<CUiItem> iDlQueue;     // downloads waiting
    TInt iVideoResumeMs;            // position to start at once the file is ready
    TBool iVideoWasPlayingAudio;
    TBool iVideoNextList;           // iVideoNext is the rest of a list (else related videos)
    // the comments under the video (the list shows them in its place; the video plays on)
    RPointerArray<CUiItem> iComments;
    TInt iCommentsReq;
    TInt iCommentsState;            // TUiLoad
    TBool iCommentsOpen;
    HBufC* iCommentsMsg;            // the count, or why they did not load
    HBufC8* iCommentsFor;           // the video they belong to

    // thumbnails for the UI
    RPointerArray<HBufC8> iThumbQ;
    CAsyncCallBack* iThumbCb;
    };
#endif
