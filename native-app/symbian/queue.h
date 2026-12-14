// queue.h: play queue (shuffle/repeat), history and item list persistence.
// Port of the queue part of pys60/player.py. Plain C++98, no network.
#ifndef YT_QUEUE_H
#define YT_QUEUE_H
#include <e32base.h>
#include <f32file.h>

enum TQKind { EQSong = 0, EQVideo = 1 };

struct TQItem
{
    TBuf<24>   iId;       // YouTube video id, or any unique id for a local file
    TBuf<128>  iTitle;
    TBuf<128>  iArtist;
    TBuf<128>  iAlbum;
    TBuf8<192> iThumb;    // thumbnail URL, opaque to the player
    TInt       iDurSecs;  // 0 = unknown
    TFileName  iPath;     // non-empty = a file on the phone (no download)
    TInt       iKind;     // TQKind
    TQItem() : iDurSecs(0), iKind(EQSong) {}
};

// RArray<T> panics USER 129 at construction when sizeof(T) > 640 (TQItem is ~1.6 KB):
// that killed 0.2.0 at startup (CLibrary::iLikes). Same API subset, one heap cell per item.
class RQItemArray
{
public:
    RQItemArray() {}
    TInt Count() const { return iP.Count(); }
    TQItem& operator[](TInt aI) { return *iP[aI]; }
    const TQItem& operator[](TInt aI) const { return *iP[aI]; }
    TInt Insert(const TQItem& aItem, TInt aPos)
    {
        TQItem* p = new TQItem(aItem);
        if (!p) return KErrNoMemory;
        TInt e = iP.Insert(p, aPos);
        if (e != KErrNone) delete p;
        return e;
    }
    TInt Append(const TQItem& aItem) { return Insert(aItem, iP.Count()); }
    void AppendL(const TQItem& aItem) { User::LeaveIfError(Append(aItem)); }
    void InsertL(const TQItem& aItem, TInt aPos) { User::LeaveIfError(Insert(aItem, aPos)); }
    void Remove(TInt aI) { delete iP[aI]; iP.Remove(aI); }
    void Reset() { iP.ResetAndDestroy(); }
    void Close() { iP.ResetAndDestroy(); }
private:
    RQItemArray(const RQItemArray&);
    RQItemArray& operator=(const RQItemArray&);
    RPointerArray<TQItem> iP;
};

enum TRepeat { ERepeatOff = 0, ERepeatAll = 1, ERepeatOne = 2 };

class CQueue : public CBase
{
public:
    static CQueue* NewL();
    ~CQueue();

    TInt Count() const { return iItems.Count(); }
    TInt Index() const { return iIndex; }
    void SetIndex(TInt aIndex) { iIndex = aIndex; }
    const TQItem& At(TInt aI) const { return iItems[aI]; }
    const TQItem* Current() const;          // NULL when empty / index invalid
    TBool Shuffle() const { return iShuffle; }
    TInt Repeat() const { return iRepeat; }
    TInt CycleRepeat();                      // off -> all -> one -> off, returns new
    void SetRepeat(TInt aR) { iRepeat = aR; }

    // Replaces the queue (songs/videos with an id only). With shuffle on, the
    // chosen song goes first and the rest is shuffled. Returns new index or -1 if none usable.
    TInt SetItemsL(const RQItemArray& aItems, TInt aIndex);
    void AddNextL(const TQItem& aItem);      // after the current song
    void AddLastL(const TQItem& aItem);
    void SetTailL(const RQItemArray& aItems);  // radio: replaces everything after current
    TInt AppendNewL(const RQItemArray& aItems); // autoplay: only ids not in the queue; returns added
    TBool Remove(TInt aI);                   // not the current one; ETrue if removed
    TBool Move(TInt aI, TInt aD);            // swap with neighbour
    void SetShuffleL(TBool aOn);
    TBool HasId(const TDesC& aId) const;

private:
    CQueue() : iIndex(-1), iShuffle(EFalse), iRepeat(ERepeatOff) {}
    void ShuffleRange(RQItemArray& aA, TInt aFrom);
    RQItemArray iItems;
    RQItemArray iOrig;                    // order before shuffle (valid while iShuffle)
    TInt iIndex;
    TBool iShuffle;
    TInt iRepeat;
};

// Saved lists of items (history, offline songs): one UTF-8 line per item.
class TItemFile
{
public:
    static void LoadL(RFs& aFs, const TDesC& aPath, RQItemArray& aOut);
    static void SaveL(RFs& aFs, const TDesC& aPath, const RQItemArray& aItems);
};

// Play history, newest first, one entry per id, capped.
class CHistory : public CBase
{
public:
    static CHistory* NewL(RFs& aFs, const TDesC& aPath, TInt aMax = 100);
    ~CHistory();
    void AddL(const TQItem& aItem);          // moves to front, saves
    const RQItemArray& Items() const { return iItems; }
    void ClearL();
private:
    CHistory(RFs& aFs, TInt aMax) : iFs(aFs), iMax(aMax) {}
    RFs& iFs;
    TInt iMax;
    TFileName iPath;
    RQItemArray iItems;
};
#endif
