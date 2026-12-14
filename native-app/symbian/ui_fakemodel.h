// ui_fakemodel: MUiModel with made-up shelves, a fake player clock, queue
// and synced lyrics, so the UI runs before core/ytm, net and player are
// wired in. Loads complete after a short delay (like the network would).
#ifndef UI_FAKEMODEL_H
#define UI_FAKEMODEL_H
#include "ui_model.h"

class CUiFakeModel : public CBase, public MUiModel
    {
public:
    static CUiFakeModel* NewL();
    ~CUiFakeModel();
    // MUiModel
    void SetObserver(MUiModelObserver* aObs) { iObs = aObs; }
    TInt Feed(TInt aFeed, const RPointerArray<CUiShelf>*& aShelves);
    void Request(TInt aFeed, const CUiItem* aItem, const TDesC& aQuery, TInt aFilter);
    const TDesC& FeedError(TInt aFeed);
    const CUiItem* Current();
    TInt PlayState() { return iState; }
    TInt PositionMs() { return iPosMs; }
    TInt DurationMs() { return iDurMs; }
    TInt AvailableMs() { return iDurMs; }
    TInt BufferingPercent() { return -1; }
    TBool Shuffle() { return iShuffle; }
    TInt Repeat() { return iRepeat; }
    TInt VolumePermille() { return iVolume; }
    TInt Queue(const RPointerArray<CUiItem>*& aItems) { aItems = &iQueue; return iIndex; }
    TInt Lyrics(const CUiLyrics*& aLyrics) { aLyrics = iLyrics; return iLyricsState; }
    TBool Liked(const CUiItem& aItem);
    void PlayItemsL(const RPointerArray<CUiItem>& aItems, TInt aIndex, TBool aShuffle);
    void Command(TInt aCmd, const CUiItem* aItem, TInt aArg);
    TInt Setting(TInt aKey) { return aKey >= 0 && aKey < ESetCount ? iSettings[aKey] : 0; }
    void SetSetting(TInt aKey, TInt aValue);
private:
    CUiFakeModel() {}
    void ConstructL();
    void Notify(TInt aWhat, TInt aFeed);
    void BuildFeedL(TInt aFeed);
    void StartTrack(TInt aIndex);
    void MakeLyricsL();
    static TInt LoadCb(TAny* aSelf);
    static TInt TickCb(TAny* aSelf);
    void Loaded();
    void Tick();
    CUiItem* ItemL(TInt aKind, TInt aN, const char* aWhat);
    CUiShelf* ShelfL(const char* aTitle, TInt aStyle, TInt aKind, TInt aCount, TInt aSeed, const char* aWhat);

    MUiModelObserver* iObs;
    RPointerArray<CUiShelf> iShelves[EFeedCount];
    TInt iFeedState[EFeedCount];
    TInt iPending;                 // feeds waiting for the fake network (bits)
    TInt iLoadMs;                  // time until the lyrics/track start (ms)
    HBufC8* iQuery;
    TInt iFilter;
    HBufC8* iSubject;              // detail page title (UTF-8)
    TInt iSubjectKind;
    CPeriodic* iLoadTimer;
    CPeriodic* iTick;
    RPointerArray<CUiItem> iQueue;
    TInt iIndex;
    TInt iState;
    TInt iPosMs;
    TInt iDurMs;
    TBool iShuffle;
    TInt iRepeat;
    TInt iVolume;
    CUiLyrics* iLyrics;
    TInt iLyricsState;
    TBool iLyricsPending;
    TBool iStartPending;
    RPointerArray<HBufC8> iLiked;
    TInt iSettings[ESetCount];
    };
#endif
