// ui_thumbs: see ui_thumbs.h
#include <imageconversion.h>
#include <bitdev.h>
#include <bitstd.h>
#include "ui_thumbs.h"
#include "ui_log.h"

CUiThumbs* CUiThumbs::NewL(RFs& aFs, MUiThumbsObserver& aObs, TDisplayMode aMode)
    {
    return new (ELeave) CUiThumbs(aFs, aObs, aMode);
    }

CUiThumbs::CUiThumbs(RFs& aFs, MUiThumbsObserver& aObs, TDisplayMode aMode)
    : CActive(EPriorityLow), iFs(aFs), iObs(aObs), iMode(aMode), iDecIdx(-1)
    {
    CActiveScheduler::Add(this);
    }

CUiThumbs::~CUiThumbs()
    {
    Cancel();
    delete iDecoder;
    delete iDecoded;
    delete iDecUrl;
    for (TInt i = 0; i < iEntries.Count(); i++)
        FreeEntry(iEntries[i]);
    iEntries.Close();
    }

void CUiThumbs::FreeEntry(TThumbEntry& e)
    {
    delete e.iUrl;
    e.iUrl = NULL;
    delete e.iPath;
    e.iPath = NULL;
    for (TInt k = 0; k < KSizes; k++)
        {
        delete e.iBmp[k];
        e.iBmp[k] = NULL;
        }
    }

TInt CUiThumbs::Find(const TDesC8& aUrl) const
    {
    for (TInt i = iEntries.Count() - 1; i >= 0; i--)
        if (*iEntries[i].iUrl == aUrl)
            return i;
    return KErrNotFound;
    }

TInt CUiThumbs::AddL(const TDesC8& aUrl)
    {
    if (iEntries.Count() >= KMaxEntries)
        Evict();
    TThumbEntry e;
    Mem::FillZ(&e, sizeof(e));
    e.iUrl = aUrl.AllocLC();
    e.iUse = ++iClock;
    iEntries.AppendL(e);
    CleanupStack::Pop();   // url, owned by the entry now
    return iEntries.Count() - 1;
    }

void CUiThumbs::Evict()
    {
    // drop the least recently used quarter (never the one being decoded)
    TInt n = iEntries.Count() / 4;
    while (n-- > 0)
        {
        TInt old = -1;
        for (TInt i = 0; i < iEntries.Count(); i++)
            {
            if (iDecUrl && *iEntries[i].iUrl == *iDecUrl) continue;
            if (old < 0 || iEntries[i].iUse < iEntries[old].iUse) old = i;
            }
        if (old < 0) return;
        FreeEntry(iEntries[old]);
        iEntries.Remove(old);
        }
    }

void CUiThumbs::TrimWide(TInt aKeep)
    {
    // free the least recently used large pictures; the entry keeps its file path
    for (;;)
        {
        TInt n = 0, old = -1, oldK = -1;
        for (TInt i = 0; i < iEntries.Count(); i++)
            for (TInt k = 0; k < KSizes; k++)
                {
                // only the large (full width) ones count: row tiles are small like squares
                if (!iEntries[i].iBmp[k] || !(iEntries[i].iSize[k] & KWide) ||
                    SizeOf(iEntries[i].iSize[k]).iWidth < KBigWide) continue;
                n++;
                if (i == aKeep) continue;
                if (old < 0 || iEntries[i].iUse < iEntries[old].iUse) { old = i; oldK = k; }
                }
        if (n <= KMaxWide || old < 0) return;
        delete iEntries[old].iBmp[oldK];
        iEntries[old].iBmp[oldK] = NULL;
        iEntries[old].iSize[oldK] = 0;
        }
    }

void CUiThumbs::Want(TThumbEntry& e, TInt aSize)
    {
    for (TInt k = 0; k < e.iNWant; k++)
        if (e.iWant[k] == aSize) return;
    if (e.iNWant < KSizes) e.iWant[e.iNWant++] = aSize;
    }

CFbsBitmap* CUiThumbs::Get(const TDesC8& aUrl, TInt aSize, TBool aFetch)
    {
    if (aUrl.Length() == 0 || aSize <= 0 || iDisabled) return NULL;
    TInt i = Find(aUrl);
    if (i < 0)
        {
        if (!aFetch) return NULL;
        TRAPD(err, i = AddL(aUrl));
        if (err != KErrNone) return NULL;
        }
    TThumbEntry& e = iEntries[i];
    e.iUse = ++iClock;
    for (TInt k = 0; k < KSizes; k++)
        if (e.iBmp[k] && e.iSize[k] == aSize)
            return e.iBmp[k];
    if (!aFetch || e.iState == EFailed) return NULL;
    Want(e, aSize);
    if (e.iState == EIdle)
        {
        e.iState = EFetching;
        if (iSource) iSource->FetchThumb(aUrl);
        else e.iState = EFailed;
        }
    else if (e.iState == EHavePath)
        Kick();
    return NULL;
    }

TBool CUiThumbs::Color(const TDesC8& aUrl, TUint32& aColor)
    {
    TInt i = Find(aUrl);
    if (i < 0 || !iEntries[i].iHasColor) return EFalse;
    aColor = iEntries[i].iColor;
    return ETrue;
    }

void CUiThumbs::FileReady(const TDesC8& aUrl, const TDesC& aPath)
    {
    TInt i = Find(aUrl);
    if (i < 0) return;
    TThumbEntry& e = iEntries[i];
    delete e.iPath;
    e.iPath = aPath.Alloc();
    e.iState = e.iPath ? EHavePath : EFailed;
    Kick();
    }

void CUiThumbs::FileFailed(const TDesC8& aUrl)
    {
    TInt i = Find(aUrl);
    if (i < 0) return;
    iEntries[i].iState = EFailed;
    iEntries[i].iNWant = 0;
    }

void CUiThumbs::FileDropped(const TDesC8& aUrl)
    {
    TInt i = Find(aUrl);
    if (i < 0) return;
    if (iEntries[i].iState == EFetching) iEntries[i].iState = EIdle;
    iEntries[i].iNWant = 0;
    }

TBool CUiThumbs::Failed(const TDesC8& aUrl) const
    {
    if (iDisabled) return ETrue;
    TInt i = Find(aUrl);
    return i >= 0 && iEntries[i].iState == EFailed;
    }

TInt CUiThumbs::PendingDecodes() const
    {
    TInt n = IsActive() ? 1 : 0;
    for (TInt i = 0; i < iEntries.Count(); i++)
        if (iEntries[i].iState == EHavePath && iEntries[i].iNWant > 0) n++;
    return n;
    }

TInt CUiThumbs::Fetching() const
    {
    TInt n = 0;
    for (TInt i = 0; i < iEntries.Count(); i++)
        if (iEntries[i].iState == EFetching) n++;
    return n;
    }

void CUiThumbs::SetPaused(TBool aPaused)
    {
    iPaused = aPaused;
    if (!aPaused) Kick();
    }

void CUiThumbs::Kick()
    {
    if (IsActive() || iPaused) return;
    // most recently wanted first
    TInt best = -1;
    for (TInt i = 0; i < iEntries.Count(); i++)
        {
        const TThumbEntry& e = iEntries[i];
        if (e.iState == EHavePath && e.iNWant > 0 && (best < 0 || e.iUse > iEntries[best].iUse))
            best = i;
        }
    if (best < 0) return;
    TRAPD(err, StartDecodeL(best));
    if (err != KErrNone)
        {
        UiLog(_L("thumb: decode start failed %d"), err);
        TInt i = iDecUrl ? Find(*iDecUrl) : best;
        // a cached file that was cleaned away (a large picture freed earlier is decoded
        // again from it): fetch it again when it is next drawn
        TBool gone = err == KErrNotFound || err == KErrPathNotFound;
        if (i >= 0) { iEntries[i].iState = gone ? EIdle : EFailed; iEntries[i].iNWant = 0; }
        delete iDecoder; iDecoder = NULL;
        delete iDecoded; iDecoded = NULL;
        delete iDecUrl; iDecUrl = NULL;
        Kick();
        }
    }

void CUiThumbs::StartDecodeL(TInt aIdx)
    {
    HB_STAGE("thumb decode start");
    TThumbEntry& e = iEntries[aIdx];
    delete iDecUrl;
    iDecUrl = NULL;
    iDecUrl = e.iUrl->AllocL();
    TInt needW = 0, needH = 0;
    for (TInt k = 0; k < e.iNWant; k++)
        {
        TSize ws = SizeOf(e.iWant[k]);
        if (ws.iWidth > needW) needW = ws.iWidth;
        if (ws.iHeight > needH) needH = ws.iHeight;
        }
    delete iDecoder;
    iDecoder = NULL;
    iDecoder = CImageDecoder::FileNewL(iFs, *e.iPath, CImageDecoder::EOptionAlwaysThread);
    TSize orig = iDecoder->FrameInfo().iOverallSizeInPixels;
    // the biggest reduction that still covers every wanted size (square: the short
    // side; 16:9: the width and the height of the crop)
    TInt red = 0;
    while (red < 3 && (orig.iWidth >> (red + 1)) >= needW && (orig.iHeight >> (red + 1)) >= needH)
        red++;
    TSize sz;
    if (iDecoder->ReducedSize(orig, red, sz) != KErrNone)
        sz = orig;
    delete iDecoded;
    iDecoded = NULL;
    iDecoded = new (ELeave) CFbsBitmap;
    User::LeaveIfError(iDecoded->Create(sz, iMode));
    iDecoder->Convert(&iStatus, *iDecoded);
    SetActive();
    }

void CUiThumbs::RunL()
    {
    HB_STAGE("thumb decode done");
    TInt status = iStatus.Int();
    TInt i = iDecUrl ? Find(*iDecUrl) : -1;
    if (status != KErrNone || i < 0)
        {
        if (i >= 0)
            {
            UiLog(_L("thumb: decode error %d"), status);
            iEntries[i].iState = EFailed;
            iEntries[i].iNWant = 0;
            }
        }
    else
        FinishL();
    delete iDecoder; iDecoder = NULL;
    delete iDecoded; iDecoded = NULL;
    HBufC8* url = iDecUrl;
    iDecUrl = NULL;
    if (status == KErrNone && i >= 0 && url)
        {
        CleanupStack::PushL(url);
        iObs.ThumbReady(*url);
        CleanupStack::PopAndDestroy(url);
        }
    else
        delete url;
    Kick();
    }

void CUiThumbs::FinishL()
    {
    TInt i = Find(*iDecUrl);
    TThumbEntry& e = iEntries[i];
    TSize ds = iDecoded->SizeInPixels();
    // centre square of the decoded picture (video thumbs are 16:9), or its centre 16:9
    TInt side = Min(ds.iWidth, ds.iHeight);
    TRect sqSrc(TPoint((ds.iWidth - side) / 2, (ds.iHeight - side) / 2), TSize(side, side));
    TInt cw = ds.iWidth, ch = ds.iWidth * 9 / 16;
    if (ch > ds.iHeight) { ch = ds.iHeight; cw = ds.iHeight * 16 / 9; }
    TRect wideSrc(TPoint((ds.iWidth - cw) / 2, (ds.iHeight - ch) / 2), TSize(cw, ch));
    TInt smallest = -1;
    TBool anyWide = EFalse;
    for (TInt w = 0; w < e.iNWant; w++)
        {
        TInt s = e.iWant[w];
        TBool wide = (s & KWide) != 0;
        TSize ts = SizeOf(s);
        const TRect& src = wide ? wideSrc : sqSrc;
        if (wide) anyWide = ETrue;
        // a free slot (or replace the least useful one)
        TInt slot = -1;
        for (TInt k = 0; k < KSizes; k++)
            if (!e.iBmp[k]) { slot = k; break; }
        if (slot < 0) { slot = w % KSizes; delete e.iBmp[slot]; e.iBmp[slot] = NULL; }
        CFbsBitmap* bmp = new (ELeave) CFbsBitmap;
        CleanupStack::PushL(bmp);
        User::LeaveIfError(bmp->Create(ts, iMode));
        CFbsBitmapDevice* dev = CFbsBitmapDevice::NewL(bmp);
        CleanupStack::PushL(dev);
        CFbsBitGc* gc = NULL;
        User::LeaveIfError(dev->CreateContext(gc));
        if (src.Size() == ts)
            gc->BitBlt(TPoint(0, 0), iDecoded, src);
        else
            gc->DrawBitmap(TRect(TPoint(0, 0), ts), iDecoded, src);
        delete gc;
        CleanupStack::PopAndDestroy(dev);
        CleanupStack::Pop(bmp);
        e.iBmp[slot] = bmp;
        e.iSize[slot] = s;
        if (smallest < 0 || ts.iWidth < SizeOf(e.iSize[smallest]).iWidth) smallest = slot;
        }
    e.iNWant = 0;
    if (anyWide) TrimWide(i);
    if (!e.iHasColor && smallest >= 0)
        {
        // average of a 5x5 grid (pys60 thumbs.color)
        CFbsBitmap* b = e.iBmp[smallest];
        TSize bs = b->SizeInPixels();
        TInt r = 0, g = 0, bl = 0, n = 0;
        for (TInt x = 0; x < 5; x++)
            for (TInt y = 0; y < 5; y++)
                {
                TRgb px;
                b->GetPixel(px, TPoint(bs.iWidth * (2 * x + 1) / 10, bs.iHeight * (2 * y + 1) / 10));
                r += px.Red(); g += px.Green(); bl += px.Blue(); n++;
                }
        e.iColor = ((TUint32)(r / n) << 16) | ((TUint32)(g / n) << 8) | (TUint32)(bl / n);
        e.iHasColor = ETrue;
        }
    }

void CUiThumbs::DoCancel()
    {
    if (iDecoder) iDecoder->Cancel();
    }

TInt CUiThumbs::RunError(TInt aError)
    {
    UiLog(_L("thumb: RunError %d"), aError);
    if (iDecUrl)
        {
        TInt i = Find(*iDecUrl);
        if (i >= 0) { iEntries[i].iState = EFailed; iEntries[i].iNWant = 0; }
        }
    delete iDecoder; iDecoder = NULL;
    delete iDecoded; iDecoded = NULL;
    delete iDecUrl; iDecUrl = NULL;
    Kick();
    return KErrNone;
    }

// ------------------------------------------------------------------ stub source
CUiStubThumbSource* CUiStubThumbSource::NewL(RFs& aFs)
    {
    CUiStubThumbSource* self = new (ELeave) CUiStubThumbSource(aFs);
    CleanupStack::PushL(self);
    self->iCb = new (ELeave) CAsyncCallBack(TCallBack(Cb, self), CActive::EPriorityLow);
    CleanupStack::Pop(self);
    return self;
    }

CUiStubThumbSource::~CUiStubThumbSource()
    {
    delete iCb;
    iQueue.ResetAndDestroy();
    }

void CUiStubThumbSource::FetchThumb(const TDesC8& aUrl)
    {
    HBufC8* u = aUrl.Alloc();
    if (!u) return;
    if (iQueue.Append(u) != KErrNone) { delete u; return; }
    iCb->CallBack();
    }

TInt CUiStubThumbSource::Cb(TAny* aSelf)
    {
    static_cast<CUiStubThumbSource*>(aSelf)->Deliver();
    return 0;
    }

void CUiStubThumbSource::Deliver()
    {
    while (iQueue.Count() > 0 && iThumbs)
        {
        HBufC8* u = iQueue[0];
        iQueue.Remove(0);
        TFileName path;
        _LIT8(KStub, "stub:");
        _LIT8(KFile, "file:");
        if (u->Left(5) == KStub)
            {
            _LIT(KDir, "E:\\retrotube\\thumbs\\");
            path.Copy(KDir);
            TBuf<32> n;
            n.Copy(u->Mid(5).Left(24));
            path.Append(n);
            path.Append(_L(".jpg"));
            }
        else if (u->Left(5) == KFile)
            path.Copy(u->Mid(5).Left(KMaxFileName));
        ::TEntry ent;
        if (path.Length() > 0 && iFs.Entry(path, ent) == KErrNone)
            iThumbs->FileReady(*u, path);
        else
            iThumbs->FileFailed(*u);
        delete u;
        }
    }
