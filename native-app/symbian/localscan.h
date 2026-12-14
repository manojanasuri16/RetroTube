// localscan.h: music files on the phone (F:\Music, E:\Music ...). Async walk (one folder per idle
// step, so the UI keeps running), ID3 tags via core id3 (mp3 only), 'loc:xxxxxxxx' ids, an index
// cache (localindex.txt: path, size, mtime, tags) so a rescan only reads new/changed files.
// Also folder-browse helpers for the folder picker.
#ifndef YT_LOCALSCAN_H
#define YT_LOCALSCAN_H
#include <e32base.h>
#include <f32file.h>
#include "queue.h"

class CLocalSong : public CBase
{
public:
    ~CLocalSong() { delete iPath; delete iTitle; delete iArtist; delete iAlbum; }
    HBufC* iPath; HBufC* iTitle; HBufC* iArtist; HBufC* iAlbum;
    TBuf<16> iId;                // "loc:%08x"
    TInt iSize, iMtime;          // change detection
    CLocalSong() : iPath(NULL), iTitle(NULL), iArtist(NULL), iAlbum(NULL), iSize(0), iMtime(0) {}
};

class MLocalScanObserver
{
public:
    virtual void LocalScanProgress(TInt /*aFound*/) {}
    virtual void LocalScanDone(TInt aErr) = 0;      // list is final (sorted by title)
};

class CLocalScan : public CBase
{
public:
    // aIndexFile: full path of the index cache. aObs may be NULL.
    static CLocalScan* NewL(RFs& aFs, const TDesC& aIndexFile, MLocalScanObserver* aObs);
    ~CLocalScan();
    void SetObserver(MLocalScanObserver* aObs) { iObs = aObs; }
    TInt LoadIndex();                                       // from the cache file (instant); KErrNotFound if none
    void StartL(const RPointerArray<HBufC>& aDirs);         // rescan (supersedes a running scan)
    void Cancel();
    TBool Scanning() const { return iIdle != NULL; }
    TInt Count() const { return iSongs.Count(); }
    const CLocalSong& At(TInt aI) const { return *iSongs[aI]; }
    void ToItem(TInt aI, TQItem& aOut) const;               // iPath set = file on the phone
    const CLocalSong* FindId(const TDesC& aId) const;
    static const TInt KMaxFiles = 3000;

    // folder picker helpers
    static void ListDrives(RFs& aFs, RPointerArray<HBufC>& aOut);                  // "C:\\", "E:\\", "F:\\" (present)
    static void ListFolders(RFs& aFs, const TDesC& aPath, RPointerArray<HBufC>& aNames);   // sub folder names, sorted, no slash
    // Copies the embedded ID3v2 cover (APIC/PIC, jpeg or png) of a song to aOut. EFalse = none.
    static TBool ExtractCover(RFs& aFs, const TDesC& aSong, const TDesC& aOut);
    static TBool ParentOf(const TDesC& aPath, TDes& aParent);   // "E:\\Music\\Rock\\" -> "E:\\Music\\"; EFalse at a drive root
private:
    CLocalScan(RFs& aFs, MLocalScanObserver* aObs) : iFs(aFs), iObs(aObs), iIdle(NULL) {}
    static TInt IdleCb(TAny* aPtr);
    TInt Step();
    void ScanDir(const TDesC& aDir);
    void AddFile(const TDesC& aDir, const TEntry& aEntry);
    void Finish(TInt aErr);
    void SaveIndex();
    void SortSongs();
    CLocalSong* FindOld(const TDesC& aPath);
    RFs& iFs;
    MLocalScanObserver* iObs;
    TFileName iIndexFile;
    CIdle* iIdle;
    RPointerArray<CLocalSong> iSongs;
    RPointerArray<CLocalSong> iOld;
    RPointerArray<HBufC> iTodo;
    RPointerArray<HBufC> iSeen;
};
#endif
