// settings.h: persisted settings (settings.txt) and the library (likes.txt, recent searches)
// under E:\Data\RetroTube\. Plain "key=value" UTF-8 lines. History / offline lists are owned by
// CPlayer (history.txt, downloads.txt in the same folder); LoadHistoryL / LoadOfflineL read them.
#ifndef YT_SETTINGS_H
#define YT_SETTINGS_H
#include <e32base.h>
#include <f32file.h>
#include "queue.h"
#include "ytstr.h"

_LIT(KDataDirDefault, "E:\\Data\\RetroTube\\");

class CSettings : public CBase
{
public:
    static CSettings* NewL(RFs& aFs, const TDesC& aDir);   // loads (missing file = defaults)
    ~CSettings();
    void Save();                                            // writes now; errors ignored (logged)

    // public state: change then call Save()
    TInt iVolumeStep;      // 0..10 (player volume)
    TInt iRepeat;          // TRepeat
    TBool iShuffle;
    TBool iAutoplay;
    TBool iRomanize;
    TBool iHighQuality;
    TInt iSleepMin;        // default sleep timer minutes, 0 = off
    TInt iIap;             // 0 = default
    RPointerArray<HBufC> iMusicDirs;   // "F:\\Music\\" ...; defaults filled when empty
    TFileName iDownloadDir;            // "" = keep in app storage
    yt::Str iLbToken;                  // ListenBrainz user token
    yt::Str iVisitor, iClientVersion;  // cached session (see CYtSession)
    TInt iSessionAt;                   // unix seconds the session was fetched
    TInt iStartOn;                     // 0 = Home, 1 = On this phone
    TBool iLastOffline;                // the last session found no network: start on the phone's music
    TBuf<24> iResumeId;                // last song (local id) and position, restored at start
    TInt iResumeMs;
    TInt iSortLiked;                   // track list sort (CUiPage TSort): liked music / other lists
    TInt iSortOther;
    TInt iVideoHeight;                 // preferred video height (144..1080), 360 = default
    const TDesC& Dir() const { return iDir; }
    void SetMusicDirsDefault();
    void AddMusicDirL(const TDesC& aDir);
    void RemoveMusicDir(TInt aI);
private:
    CSettings(RFs& aFs) : iFs(aFs) {}
    void LoadL();
    void SaveL();
    RFs& iFs;
    TFileName iDir, iFile;
};

class CLibrary : public CBase
{
public:
    static CLibrary* NewL(RFs& aFs, const TDesC& aDir);
    ~CLibrary();
    // likes (cache of the liked songs, newest first; the account copy is separate)
    const RQItemArray& Likes() const { return iLikes; }
    TBool IsLiked(const TDesC& aId) const;
    TBool AddLikeL(const TQItem& aItem);        // ETrue if added
    TBool RemoveLike(const TDesC& aId);         // ETrue if it was there
    TBool ToggleLikeL(const TQItem& aItem);     // returns new liked state
    // recent searches, newest first, max 10
    const RPointerArray<HBufC>& Searches() const { return iSearches; }
    void AddSearchL(const TDesC& aQuery);
    void ClearSearches();
    // CPlayer's files (read-only snapshots)
    void LoadHistoryL(RQItemArray& aOut);
    void LoadOfflineL(RQItemArray& aOut);
private:
    CLibrary(RFs& aFs) : iFs(aFs) {}
    void LoadL();
    void SaveLikes();
    void SaveSearches();
    RFs& iFs;
    TFileName iDir;
    RQItemArray iLikes;
    RPointerArray<HBufC> iSearches;
};
#endif
