#include "thumbs.h"
#include "log.h"
#include <bitdev.h>
#include <gdi.h>

CThumbs::CThumbs(CNetHub& aHub, RFs& aFs, MThumbObserver& aObs)
    : CActive(EPriorityLow), iHub(aHub), iFs(aFs), iObs(aObs), iClock(0), iMaxBmp(64), iPaused(EFalse),
      iDec(NULL), iRaw(NULL), iDecUrl(NULL), iNextTag(1)
{
    iFailLogs = 0;
}

CThumbs* CThumbs::NewL(CNetHub& aHub, RFs& aFs, const TDesC& aDir, MThumbObserver& aObs)
{
    CThumbs* t = new (ELeave) CThumbs(aHub, aFs, aObs);
    CleanupStack::PushL(t);
    t->ConstructL(aDir);
    CleanupStack::Pop();
    return t;
}

void CThumbs::ConstructL(const TDesC& aDir)
{
    iDir.Copy(aDir);
    if (iDir.Length() == 0 || iDir[iDir.Length() - 1] != '\\') iDir.Append('\\');
    iFs.MkDirAll(iDir);
    CActiveScheduler::Add(this);
}

CThumbs::~CThumbs()
{
    Cancel();
    iHub.CancelClient(*this);
    delete iDec;
    delete iRaw;
    delete iDecUrl;
    iPending.ResetAndDestroy();
    iWait.ResetAndDestroy();
    for (TInt i = 0; i < iBmps.Count(); i++) { delete iBmps[i].iUrl; delete iBmps[i].iBmp; }
    iBmps.Close();
    for (TInt i = 0; i < iWants.Count(); i++) delete iWants[i].iUrl;
    iWants.Close();
}

TUint32 CThumbs::Hash(const TDesC8& aUrl)
{
    TUint32 h = 5381;
    for (TInt i = 0; i < aUrl.Length(); i++) h = ((h << 5) + h) ^ aUrl[i];
    return h;
}

void CThumbs::PathFor(const TDesC8& aUrl, TDes& aPath)
{
    aPath.Copy(iDir);
    aPath.AppendNumFixedWidth(Hash(aUrl), EHex, 8);
    aPath.Append(_L(".jpg"));
}

TBool CThumbs::FilePath(const TDesC8& aUrl, TDes& aPath)
{
    PathFor(aUrl, aPath);
    TEntry e;
    return iFs.Entry(aPath, e) == KErrNone && e.iSize > 0;
}

void CThumbs::Fetch(const TDesC8& aUrl)
{
    if (aUrl.Length() == 0) return;
    TFileName p;
    if (FilePath(aUrl, p)) { iObs.ThumbReady(aUrl); return; }      // disk cache hit: no network
    if (iHub.Net().Offline()) { iObs.ThumbDropped(aUrl); return; }  // no request loop while offline
    for (TInt i = 0; i < iPending.Count(); i++) if (*iPending[i] == aUrl) return;
    for (TInt i = 0; i < iWait.Count(); i++)
        if (*iWait[i] == aUrl) {
            // asked again: it is on screen now, move it to the front (newest)
            HBufC8* u = iWait[i];
            iWait.Remove(i);
            if (iWait.Append(u) != KErrNone) { delete u; iObs.ThumbDropped(aUrl); }
            return;
        }
    if (iPending.Count() < KMaxInFlight) { Send(aUrl); return; }
    HBufC8* u = aUrl.Alloc();
    if (!u || iWait.Append(u) != KErrNone) { delete u; iObs.ThumbDropped(aUrl); return; }
    while (iWait.Count() > KMaxWait) {
        // the oldest wish is far off screen by now
        HBufC8* old = iWait[0];
        iWait.Remove(0);
        iObs.ThumbDropped(*old);
        delete old;
    }
}

TBool CThumbs::Send(const TDesC8& aUrl)
{
    HBufC8* u = aUrl.Alloc();
    if (!u) { iObs.ThumbDropped(aUrl); return EFalse; }
    if (iPending.Append(u) != KErrNone) { delete u; iObs.ThumbDropped(aUrl); return EFalse; }
    TInt id = iHub.Thumb(*this, Hash(aUrl), aUrl);
    if (id <= 0) {
        iPending.Remove(iPending.Count() - 1);
        delete u;
        iObs.ThumbDropped(aUrl);   // queue full etc.: may be asked again
        return EFalse;
    }
    return ETrue;
}

void CThumbs::SendWaiting()
{
    while (iPending.Count() < KMaxInFlight && iWait.Count() > 0) {
        HBufC8* u = iWait[iWait.Count() - 1];
        iWait.Remove(iWait.Count() - 1);
        TFileName p;
        if (FilePath(*u, p)) iObs.ThumbReady(*u);
        else Send(*u);
        delete u;
    }
}

void CThumbs::DropAll()
{
    while (iWait.Count() > 0) {
        HBufC8* u = iWait[iWait.Count() - 1];
        iWait.Remove(iWait.Count() - 1);
        iObs.ThumbDropped(*u);
        delete u;
    }
}

void CThumbs::NetReply(TInt aTag, TInt aErr, TInt aHttp, const TDesC8& aBody)
{
    TInt idx = -1;
    for (TInt i = 0; i < iPending.Count(); i++) if (Hash(*iPending[i]) == (TUint32)aTag) { idx = i; break; }
    if (idx < 0) return;
    HBufC8* url = iPending[idx];
    iPending.Remove(idx);
    TBool ok = EFalse;
    if (aErr == KErrNone && aBody.Length() > 0) {
        TFileName p;
        PathFor(*url, p);
        RFile f;
        if (f.Replace(iFs, p, EFileWrite) == KErrNone) {
            ok = f.Write(aBody) == KErrNone;
            f.Close();
            if (!ok) iFs.Delete(p);
        }
    } else if (iFailLogs++ % 20 == 0) LogF("thumb failed net %d http %d (%d so far)", aErr, aHttp, iFailLogs);
    if (ok) {
        iObs.ThumbReady(*url);
        if (!IsActive() && !iDec) StartNext();     // a bitmap may be waiting for this file
    } else if (aErr == -14 /* RTLS_E_NET */ || iHub.Net().Offline()) {
        iObs.ThumbDropped(*url);
        DropAll();            // offline: stop here, the UI asks again when it draws them
    } else if (aHttp >= 400 && aHttp < 500) iObs.ThumbFailed(*url);   // gone for good
    else iObs.ThumbDropped(*url);                                     // timeout etc.: later
    delete url;
    SendWaiting();
}

TInt CThumbs::FindBmp(const TDesC8& aUrl, const TSize& aSize)
{
    for (TInt i = 0; i < iBmps.Count(); i++)
        if (iBmps[i].iSize == aSize && *iBmps[i].iUrl == aUrl) return i;
    return -1;
}

void CThumbs::AddWant(const TDesC8& aUrl, const TSize& aSize)
{
    for (TInt i = 0; i < iWants.Count(); i++)
        if (iWants[i].iSize == aSize && *iWants[i].iUrl == aUrl) return;
    if (iDecUrl && *iDecUrl == aUrl && iDecSize == aSize) return;
    TWant w;
    w.iUrl = aUrl.Alloc();
    w.iSize = aSize;
    if (!w.iUrl) return;
    if (iWants.Append(w) != KErrNone) delete w.iUrl;
    while (iWants.Count() > 48) { delete iWants[0].iUrl; iWants.Remove(0); }   // drop the oldest wishes
}

CFbsBitmap* CThumbs::Bitmap(const TDesC8& aUrl, const TSize& aSize)
{
    if (aUrl.Length() == 0 || aSize.iWidth <= 0 || aSize.iHeight <= 0) return NULL;
    TInt i = FindBmp(aUrl, aSize);
    if (i >= 0) { iBmps[i].iUse = ++iClock; return iBmps[i].iBmp; }
    TFileName p;
    if (!FilePath(aUrl, p)) { Fetch(aUrl); AddWant(aUrl, aSize); return NULL; }
    AddWant(aUrl, aSize);
    if (!IsActive() && !iDec && !iPaused) StartNext();
    return NULL;
}

void CThumbs::SetPaused(TBool aPaused)
{
    iPaused = aPaused;
    if (!aPaused && !IsActive() && !iDec) StartNext();
}

void CThumbs::Cancel2()
{
    iHub.CancelClient(*this);
    iPending.ResetAndDestroy();
    iWait.ResetAndDestroy();
    for (TInt i = 0; i < iWants.Count(); i++) delete iWants[i].iUrl;
    iWants.Reset();
}

void CThumbs::Evict()
{
    while (iBmps.Count() > iMaxBmp) {
        TInt oldest = 0;
        for (TInt i = 1; i < iBmps.Count(); i++) if (iBmps[i].iUse < iBmps[oldest].iUse) oldest = i;
        delete iBmps[oldest].iUrl;
        delete iBmps[oldest].iBmp;
        iBmps.Remove(oldest);
    }
}

void CThumbs::StartNext()
{
    if (iPaused || iDec || IsActive()) return;
    // newest wish first, one whose file is on disk
    for (TInt i = iWants.Count() - 1; i >= 0; i--) {
        TFileName p;
        if (!FilePath(*iWants[i].iUrl, p)) continue;
        HBufC8* url = iWants[i].iUrl;
        TSize sz = iWants[i].iSize;
        iWants.Remove(i);
        if (FindBmp(*url, sz) >= 0) { delete url; i = iWants.Count(); continue; }
        TRAPD(err, {
            iDec = CImageDecoder::FileNewL(iFs, p, CImageDecoder::EOptionNone);
            iRaw = new (ELeave) CFbsBitmap;
            User::LeaveIfError(iRaw->Create(iDec->FrameInfo().iOverallSizeInPixels, EColor16M));
        });
        if (err != KErrNone) {
            delete iDec; iDec = NULL; delete iRaw; iRaw = NULL;
            iObs.ThumbFailed(*url);
            delete url;
            i = iWants.Count();
            continue;
        }
        iDecUrl = url;
        iDecSize = sz;
        iDec->Convert(&iStatus, *iRaw);
        SetActive();
        return;
    }
}

void CThumbs::RunL()
{
    FinishDecode(iStatus.Int());
}

void CThumbs::DoCancel()
{
    if (iDec) iDec->Cancel();
}

TInt CThumbs::RunError(TInt aErr)
{
    LogF("thumb decode leave %d", aErr);
    return KErrNone;
}

void CThumbs::FinishDecode(TInt aErr)
{
    HBufC8* url = iDecUrl;
    iDecUrl = NULL;
    TSize sz = iDecSize;
    delete iDec; iDec = NULL;
    CFbsBitmap* raw = iRaw;
    iRaw = NULL;
    CFbsBitmap* out = NULL;
    TInt err = aErr;
    if (err == KErrNone) {
        out = new CFbsBitmap;
        if (!out) err = KErrNoMemory;
        else {
            err = out->Create(sz, EColor16M);
            if (err == KErrNone) {
                CFbsBitmapDevice* dev = NULL;
                CFbsBitGc* gc = NULL;
                TRAP(err, dev = CFbsBitmapDevice::NewL(out); CleanupStack::PushL(dev);
                    User::LeaveIfError(dev->CreateContext(gc)); CleanupStack::PushL(gc);
                    gc->DrawBitmap(TRect(TPoint(0, 0), sz), raw);
                    CleanupStack::PopAndDestroy(2));
            }
        }
    }
    delete raw;
    if (err == KErrNone && out) {
        TBmp b;
        b.iUrl = url; b.iSize = sz; b.iBmp = out; b.iUse = ++iClock;
        if (iBmps.Append(b) == KErrNone) {
            Evict();
            iObs.ThumbReady(*url);
            url = NULL;   // owned by the entry now
            out = NULL;
        }
    }
    if (out) delete out;
    if (url) { if (err != KErrNone) iObs.ThumbFailed(*url); delete url; }
    StartNext();
}
