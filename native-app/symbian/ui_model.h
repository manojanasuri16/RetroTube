// ui_model: what the UI shows and the interface it pulls it through.
// The integration feeds it from core/ytm (yt::Shelf / yt::Item, UTF-8
// std::string): CUiItem::NewL takes plain UTF-8 char pointers so a yt::Item
// converts with .c_str(). Until then CUiFakeModel (ui_fakemodel.cpp) serves
// made-up shelves, a fake player clock and synced lyrics.
#ifndef UI_MODEL_H
#define UI_MODEL_H
#include <e32base.h>

enum TUiKind { EKindSong = 0, EKindVideo, EKindAlbum, EKindPlaylist, EKindArtist, EKindMood,
               EKindText };   // EKindText: a row that only shows text (a comment), no action

class CUiItem : public CBase
    {
public:
    // UTF-8 in (NULL = empty). Text goes through the romanise hook (ui_text.h).
    static CUiItem* NewL(TInt aKind, const char* aId, const char* aTitle, const char* aArtist,
                         const char* aAlbum, const char* aSub, const char* aThumb, TInt aDurSecs);
    ~CUiItem();
    CUiItem* CloneL() const;
    TInt iKind;
    HBufC8* iId;          // video / browse id (UTF-8)
    HBufC* iTitle;
    HBufC* iArtist;
    HBufC* iAlbum;
    HBufC* iSub;          // "Artist . 3:21" style line when the parser makes one
    HBufC8* iThumb;       // thumbnail URL (UTF-8), empty = none
    TInt iDurSecs;
    TUint32 iColor;       // placeholder / mood colour (0 = theme default)
    // integration extras (UTF-8, NULL = none): playlist id to play an album /
    // playlist, browse params (moods), the text before romanising (lyrics,
    // scrobbling, the queue need the original)
    HBufC8* iPlid;
    HBufC8* iParams;
    HBufC8* iRawTitle;
    HBufC8* iRawArtist;
    HBufC8* iAvatar;      // channel picture URL (UTF-8), NULL = none
    HBufC* iBadge;        // thumbnail badge: "LIVE", "Upcoming", "11 videos"; NULL = none
    TBool IsTrack() const { return iKind == EKindSong || iKind == EKindVideo; }
    };

// a library / settings row the model supplies (MUiModel::RowsL)
class CUiRow : public CBase
    {
public:
    // aIcon < 0: a section title (aTitle only)
    static CUiRow* NewLC(TInt aArg, const TDesC& aTitle, const TDesC& aSub, TInt aIcon);
    ~CUiRow();
    TInt iArg;
    TInt iIcon;
    HBufC* iTitle;
    HBufC* iSub;
    };

enum TUiShelfStyle { EShelfAuto = 0, EShelfList, EShelfRow };

class CUiShelf : public CBase
    {
public:
    static CUiShelf* NewL(const char* aTitle, TInt aStyle = EShelfAuto);
    ~CUiShelf();
    void AppendL(CUiItem* aItem) { iItems.AppendL(aItem); }   // takes ownership
    HBufC* iTitle;
    HBufC* iStrap;        // small caps line above the title, may be NULL
    TInt iStyle;
    RPointerArray<CUiItem> iItems;
    };

class CUiLyrics : public CBase
    {
public:
    ~CUiLyrics();
    void AppendL(TInt aMs, const char* aLine);
    TBool iSynced;
    RArray<TInt> iTimes;        // ms per line (synced)
    RPointerArray<HBufC> iLines;
    };

enum TUiLoad { ELoadNone = 0, ELoadBusy, ELoadOk, ELoadError };
enum TUiFeed { EFeedHome = 0, EFeedExplore, EFeedSearch, EFeedDetail, EFeedRelated, EFeedCount };
enum TUiPlayState { EUiStopped = 0, EUiLoading, EUiPlaying, EUiPaused, EUiError };
enum TUiRepeat { EUiRepeatOff = 0, EUiRepeatAll, EUiRepeatOne };

enum TUiCommand
    {
    ECmdToggle = 1, ECmdNext, ECmdPrev, ECmdSeekMs, ECmdJump, ECmdLike, ECmdDislike,
    ECmdShuffle, ECmdRepeat, ECmdVolume, ECmdItemMenu, ECmdQueueMenu, ECmdPlayerMenu
    };

enum TUiSetting { ESetRomanize = 0, ESetAutoplay, ESetHighQuality, ESetSortLiked, ESetSortOther, ESetCount };

// MUiModel::Bulk operations (multi-select on track lists)
enum TUiBulk { EBulkDownload = 1, EBulkQueue, EBulkPlaylist };

// what changed (MUiModelObserver::ModelChanged bit flags)
enum TUiChange
    {
    EChgFeed = 1,         // a feed's state/content (aFeed tells which, -1 = all)
    EChgPlayer = 2,       // current item / play state
    EChgPosition = 4,     // position only (1 s ticks)
    EChgQueue = 8,
    EChgLyrics = 16,
    EChgLibrary = 32
    };

class MUiHost;
class MVideoPanel;

class MUiModelObserver
    {
public:
    virtual void ModelChanged(TInt aWhat, TInt aFeed) = 0;
    };

class MUiModel
    {
public:
    virtual ~MUiModel() {}
    virtual void SetObserver(MUiModelObserver* aObs) = 0;
    // feeds: state + the shelves (valid until the next EChgFeed for that feed)
    virtual TInt Feed(TInt aFeed, const RPointerArray<CUiShelf>*& aShelves) = 0;
    // start (re)loading: aItem for detail/related, aQuery+aFilter for search
    virtual void Request(TInt aFeed, const CUiItem* aItem, const TDesC& aQuery, TInt aFilter) = 0;
    virtual const TDesC& FeedError(TInt aFeed) = 0;
    // player
    virtual const CUiItem* Current() = 0;
    virtual TInt PlayState() = 0;
    virtual TInt PositionMs() = 0;
    virtual TInt DurationMs() = 0;
    virtual TInt AvailableMs() = 0;          // buffered / downloaded so far
    virtual TInt BufferingPercent() = 0;     // -1 = unknown
    virtual TBool Shuffle() = 0;
    virtual TInt Repeat() = 0;
    virtual TInt VolumePermille() = 0;
    virtual TInt Queue(const RPointerArray<CUiItem>*& aItems) = 0;   // returns the current index
    virtual TInt Lyrics(const CUiLyrics*& aLyrics) = 0;              // TUiLoad
    virtual TBool Liked(const CUiItem& aItem) = 0;
    // play aItems[aIndex] with the rest as the queue (copies what it needs)
    virtual void PlayItemsL(const RPointerArray<CUiItem>& aItems, TInt aIndex, TBool aShuffle) = 0;
    virtual void Command(TInt aCmd, const CUiItem* aItem, TInt aArg) = 0;
    virtual TInt Setting(TInt aKey) = 0;
    virtual void SetSetting(TInt aKey, TInt aValue) = 0;
    // ---- optional (the real model); the defaults keep CUiFakeModel as it was
    virtual void SetHost(MUiHost* /*aHost*/) {}
    // rows of the library / settings page (aPage = TUiPageType); EFalse = built-in rows
    virtual TBool RowsL(TInt /*aPage*/, RPointerArray<CUiRow>& /*aRows*/) { return EFalse; }
    // a UI action (TUiActType) the model does itself (menus, library rows,
    // settings rows); ETrue = handled, EFalse = the view's default
    virtual TBool UiAction(TInt /*aAct*/, TInt /*aArg*/, const CUiItem* /*aItem*/) { return EFalse; }
    // string lists (TUiStrings); returns the selected index (chips) or -1
    virtual TInt Strings(TInt /*aWhich*/, const RPointerArray<HBufC>*& aOut) { aOut = NULL; return -1; }
    // a next page for the feed exists / load it (EChgFeed follows)
    virtual TBool CanMore(TInt /*aFeed*/) { return EFalse; }
    virtual void More(TInt /*aFeed*/) {}
    // a next page for the feed is being loaded now
    virtual TBool MoreBusy(TInt /*aFeed*/) { return EFalse; }
    // 0 = not a download, 1 = download queued / loading, 2 = saved on the phone
    virtual TInt DownloadMark(const CUiItem& /*aItem*/) { return 0; }
    // an operation on many songs (TUiBulk); the model toasts the outcome
    virtual void Bulk(TInt /*aOp*/, const RPointerArray<CUiItem>& /*aItems*/) {}
    };

enum TUiStrings { EStrRecent = 0, EStrSuggest, EStrChips };

// The watch screen (the list under the video): the model fills it, the view draws it.
// TUiActType EActWatchBtn takes one of these as its arg; EActWatchOpen the up next index.
enum TUiWatchBtn
    {
    EWBLike = 0, EWBDislike, EWBSubscribe, EWBChannel, EWBDownload, EWBListen, EWBSave,
    EWBQuality, EWBComments, EWBSleep, EWBAutoplay, EWBCommentsClose
    };

class CUiWatchInfo : public CBase
    {
public:
    CUiWatchInfo();
    ~CUiWatchInfo();
    void ResetL(const CUiItem& aItem);        // a new video: its item, the rest empty
    static void SetL(HBufC*& aDst, const TDesC& aText);
    static void Set8L(HBufC8*& aDst, const TDesC8& aText);
    CUiItem* iItem;       // the video (owned)
    HBufC* iViews;        // "23M views"
    HBufC* iAge;          // "12 years ago"
    HBufC* iChannel;
    HBufC* iSubs;         // "1.26M subscribers"
    HBufC* iLikes;        // "110K"
    HBufC* iDesc;
    HBufC8* iAvatar;      // channel picture URL
    HBufC8* iChannelId;
    TInt iLike;           // 1 liked, -1 disliked, 0 neither
    TInt iSubscribed;     // 1, 0, -1 unknown (signed out / no button)
    TBool iSaved;         // downloaded to the phone
    TBool iSignedIn;
    TBool iAutoplay;
    TBool iLoaded;        // the watch page answered (views, channel...)
    TBool iNextLoading;   // up next still coming
    const RPointerArray<CUiItem>* iNext;   // up next (not owned)
    // the comments, shown in place of the list while the video plays on
    TBool iComments;      // open
    TInt iCommentsState;  // TUiLoad
    HBufC* iCommentsMsg;  // the count ("5,271"), or why they did not load
    const RPointerArray<CUiItem>* iCommentList;   // not owned: title = text, sub = "author . age . likes"
    };

// What the model may ask of the view (CUiView implements it).
class MUiHost
    {
public:
    virtual void HostToast(const TDesC& aText) = 0;
    // a list page of items (takes the items, aItems is left empty). aReplace:
    // when the top page has aKey, its items are replaced instead (no push)
    virtual void HostListL(const TDesC& aTitle, const TDesC& aEmpty, RPointerArray<CUiItem>& aItems,
                           TInt aKey, TBool aReplace) = 0;
    virtual void HostOpenL(TInt aPageType, const CUiItem* aItem) = 0;   // detail / settings / search
    virtual void HostRefresh() = 0;          // rebuild the page on top (rows changed)
    virtual void HostBack() = 0;
    virtual void HostExit() = 0;
    virtual TInt HostPageType() = 0;         // TUiPageType of the page on top
    virtual TInt HostPageKey() = 0;          // key of a list page from HostListL, else 0
    // the watch screen's list under the video: what it shows changed (NULL: no video);
    // the info stays the model's and lives until the next call
    virtual void HostWatch(const CUiWatchInfo* /*aInfo*/) {}
    virtual MVideoPanel* HostVideoPanel() { return NULL; }
    };

// Where thumbnails come from: the UI asks for a URL, the source later calls
// CUiThumbs::FileReady(url, path) or FileFailed(url).
class MUiThumbSource
    {
public:
    virtual void FetchThumb(const TDesC8& aUrl) = 0;
    };
#endif
