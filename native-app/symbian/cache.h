// cache.h: index of songs cached on the card (id -> seconds, partial, time,
// duration, loudness, exported file). Port of Player.cache / _save_cache.
// The index is a small text file; the audio files live in the cache folder as <id>.aac.
#ifndef YT_CACHE_H
#define YT_CACHE_H
#include <e32base.h>
#include <f32file.h>

const TInt KMaxCache = 40;   // songs kept on the card (offline songs do not count)

struct TCacheEntry
{
    TBuf<24>  iId;
    TInt      iSecsMs;      // audio converted when the download finished
    TInt      iPartial;
    TInt      iTime;        // seconds since 2000 style stamp, only used for ordering
    TInt      iDurMs;
    TInt      iLoudCb;      // 1/100 dB or KMinTInt
    TFileName iFile;        // set once exported to the download folder
    TCacheEntry() : iSecsMs(0), iPartial(0), iTime(0), iDurMs(0), iLoudCb(KMinTInt) {}
};

class CCache : public CBase
{
public:
    static CCache* NewL(RFs& aFs, const TDesC& aDir);   // dir: "E:\\...\\cache\\" (created)
    ~CCache();

    // <dir><id>.aac, or the exported file when there is one
    void SongPath(const TDesC& aId, TDes& aOut) const;
    TBool Exists(const TDesC& aId) const;        // entry present AND file on card
    TCacheEntry* Find(const TDesC& aId);
    void PutL(const TCacheEntry& aEntry);        // add/replace, then save
    void RemoveL(const TDesC& aId, TBool aDeleteFile);
    // drops the oldest entries over KMaxCache (not aKeepId, not entries
    // for which aIsOffline returns ETrue) and deletes their files
    typedef TBool (*TKeepFn)(const TDesC& aId, TAny* aCtx);
    void TrimL(TKeepFn aKeep, TAny* aCtx, const TDesC& aPlayingId);
    // deletes all except playing/offline; returns count
    TInt ClearL(TKeepFn aKeep, TAny* aCtx, const TDesC& aPlayingId);
    void SaveL();
    const TDesC& Dir() const { return iDir; }

private:
    CCache(RFs& aFs) : iFs(aFs) {}
    void LoadL();
    RFs& iFs;
    TFileName iDir;
    TFileName iIndex;
    RArray<TCacheEntry> iEntries;
};
#endif
