// ui_thumbs: thumbnail cache. Async JPEG decode with CImageDecoder on its own
// thread (EOptionAlwaysThread) so the UI thread never stalls, scaled once to
// each square size the UI asks for, plus the average colour (player tint).
#ifndef UI_THUMBS_H
#define UI_THUMBS_H
#include <e32base.h>
#include <f32file.h>
#include <fbs.h>
#include "ui_model.h"

class CImageDecoder;

class MUiThumbsObserver
    {
public:
    virtual void ThumbReady(const TDesC8& aUrl) = 0;
    };

class CUiThumbs : public CActive
    {
public:
    static CUiThumbs* NewL(RFs& aFs, MUiThumbsObserver& aObs, TDisplayMode aMode);
    ~CUiThumbs();
    void SetSource(MUiThumbSource* aSource) { iSource = aSource; }
    // the cached aSize x aSize bitmap, or NULL (then it is fetched/decoded and
    // ThumbReady(url) follows). aFetch = EFalse only looks. aSize = Wide(w) asks
    // for a w x w*9/16 picture (the centre 16:9 of the image) instead of a square.
    enum { KWide = 0x10000 };
    static TInt Wide(TInt aWidth) { return KWide | aWidth; }
    static TSize SizeOf(TInt aKey)
        { TInt w = aKey & 0xFFFF; return TSize(w, (aKey & KWide) ? w * 9 / 16 : w); }
    CFbsBitmap* Get(const TDesC8& aUrl, TInt aSize, TBool aFetch = ETrue);
    TBool Color(const TDesC8& aUrl, TUint32& aColor);
    // from the source
    void FileReady(const TDesC8& aUrl, const TDesC& aPath);
    void FileFailed(const TDesC8& aUrl);
    void FileDropped(const TDesC8& aUrl);     // not fetched now (offline / too many): ask again when drawn
    TBool Failed(const TDesC8& aUrl) const;   // known bad (or thumbnails disabled): no point asking
    TInt PendingDecodes() const;              // waiting + running decodes (heartbeat)
    TInt Fetching() const;                    // asked from the source, no answer yet
    void SetDisabled(TBool aOff) { iDisabled = aOff; }   // debug: nothumbs.txt
    // UI busy scrolling: hold decodes back (they run on a thread, but scaling
    // the result happens here)
    void SetPaused(TBool aPaused);
private:
    // KMaxWide: large 16:9 pictures kept at once (a 360 px one is ~250 KB);
    // older ones are freed and decoded again from the cached file when shown
    enum { KSizes = 4, KMaxEntries = 160, KMaxWide = 12, KBigWide = 240 };
    enum TState { EIdle = 0, EFetching, EHavePath, EFailed };
    struct TThumbEntry
        {
        HBufC8* iUrl;
        HBufC* iPath;
        TInt iState;
        TInt iSize[KSizes];
        CFbsBitmap* iBmp[KSizes];
        TInt iWant[KSizes];
        TInt iNWant;
        TUint32 iColor;
        TBool iHasColor;
        TUint32 iUse;
        };
    CUiThumbs(RFs& aFs, MUiThumbsObserver& aObs, TDisplayMode aMode);
    TInt Find(const TDesC8& aUrl) const;
    TInt AddL(const TDesC8& aUrl);
    void FreeEntry(TThumbEntry& e);
    void Evict();
    void TrimWide(TInt aKeep);
    void Want(TThumbEntry& e, TInt aSize);
    void Kick();
    void StartDecodeL(TInt aIdx);
    void FinishL();
    void RunL();
    void DoCancel();
    TInt RunError(TInt aError);
    RFs& iFs;
    MUiThumbsObserver& iObs;
    TDisplayMode iMode;
    MUiThumbSource* iSource;
    RArray<TThumbEntry> iEntries;
    TUint32 iClock;
    CImageDecoder* iDecoder;
    CFbsBitmap* iDecoded;
    TInt iDecIdx;           // entry being decoded (-1 none)
    HBufC8* iDecUrl;        // its url (entries may move while decoding)
    TBool iPaused;
    TBool iDisabled;
    };

// Stub source until net is wired in: "stub:N" -> E:\retrotube\thumbs\N.jpg,
// "file:<path>" -> <path>; missing files fail (placeholder stays).
class CUiStubThumbSource : public CBase, public MUiThumbSource
    {
public:
    static CUiStubThumbSource* NewL(RFs& aFs);
    ~CUiStubThumbSource();
    void SetThumbs(CUiThumbs* aThumbs) { iThumbs = aThumbs; }
    void FetchThumb(const TDesC8& aUrl);
private:
    static TInt Cb(TAny* aSelf);
    void Deliver();
    RFs& iFs;
    CUiThumbs* iThumbs;
    RPointerArray<HBufC8> iQueue;
    CAsyncCallBack* iCb;
    CUiStubThumbSource(RFs& aFs) : iFs(aFs) {}
    };
#endif
