#include "cache.h"
#include <utf.h>

__ASSERT_COMPILE(sizeof(TCacheEntry) < 640);     // RArray<T> panics USER 129 otherwise

CCache* CCache::NewL(RFs& aFs, const TDesC& aDir)
{
    CCache* c = new (ELeave) CCache(aFs);
    CleanupStack::PushL(c);
    c->iDir.Copy(aDir);
    if (c->iDir.Length() == 0 || c->iDir[c->iDir.Length() - 1] != '\\') c->iDir.Append('\\');
    aFs.MkDirAll(c->iDir);
    c->iIndex.Copy(c->iDir);
    c->iIndex.Append(_L("index.txt"));
    TRAPD(e, c->LoadL());
    if (e != KErrNone) c->iEntries.Reset();
    CleanupStack::Pop();
    return c;
}

CCache::~CCache() { iEntries.Close(); }

void CCache::SongPath(const TDesC& aId, TDes& aOut) const
{
    for (TInt i = 0; i < iEntries.Count(); i++)
        if (iEntries[i].iId == aId && iEntries[i].iFile.Length() > 0) {
            aOut.Copy(iEntries[i].iFile);
            return;
        }
    aOut.Copy(iDir);
    aOut.Append(aId);
    aOut.Append(_L(".aac"));
}

TCacheEntry* CCache::Find(const TDesC& aId)
{
    for (TInt i = 0; i < iEntries.Count(); i++)
        if (iEntries[i].iId == aId) return &iEntries[i];
    return NULL;
}

TBool CCache::Exists(const TDesC& aId) const
{
    TBool have = EFalse;
    for (TInt i = 0; i < iEntries.Count(); i++)
        if (iEntries[i].iId == aId) have = ETrue;
    if (!have) return EFalse;
    TFileName p;
    SongPath(aId, p);
    TEntry e;
    return iFs.Entry(p, e) == KErrNone;
}

void CCache::PutL(const TCacheEntry& aEntry)
{
    TCacheEntry* e = Find(aEntry.iId);
    if (e) *e = aEntry;
    else User::LeaveIfError(iEntries.Append(aEntry));
    SaveL();
}

void CCache::RemoveL(const TDesC& aId, TBool aDeleteFile)
{
    for (TInt i = 0; i < iEntries.Count(); i++) {
        if (iEntries[i].iId == aId) {
            if (aDeleteFile) {
                TFileName p;
                SongPath(aId, p);
                iFs.Delete(p);
            }
            iEntries.Remove(i);
            break;
        }
    }
    SaveL();
}

void CCache::TrimL(TKeepFn aKeep, TAny* aCtx, const TDesC& aPlayingId)
{
    for (;;) {
        TInt n = 0, oldest = -1;
        for (TInt i = 0; i < iEntries.Count(); i++) {
            if (aKeep && aKeep(iEntries[i].iId, aCtx)) continue;
            n++;
            if (iEntries[i].iId == aPlayingId) continue;
            if (oldest < 0 || iEntries[i].iTime < iEntries[oldest].iTime) oldest = i;
        }
        if (n <= KMaxCache || oldest < 0) break;
        TFileName p;
        SongPath(iEntries[oldest].iId, p);
        iFs.Delete(p);
        iEntries.Remove(oldest);
    }
    SaveL();
}

TInt CCache::ClearL(TKeepFn aKeep, TAny* aCtx, const TDesC& aPlayingId)
{
    TInt n = 0;
    for (TInt i = iEntries.Count() - 1; i >= 0; i--) {
        if (iEntries[i].iId == aPlayingId || (aKeep && aKeep(iEntries[i].iId, aCtx))) continue;
        TFileName p;
        SongPath(iEntries[i].iId, p);
        iFs.Delete(p);
        iEntries.Remove(i);
        n++;
    }
    SaveL();
    return n;
}

// one line per entry: id \t secsMs \t partial \t time \t durMs \t loudCb \t file(utf8)
void CCache::SaveL()
{
    RBuf8 out;
    out.CreateL(4096);
    CleanupClosePushL(out);
    for (TInt i = 0; i < iEntries.Count(); i++) {
        const TCacheEntry& e = iEntries[i];
        TBuf8<24> id8;
        id8.Copy(e.iId);
        TBuf8<96> nums;
        nums.Format(_L8("\t%d\t%d\t%d\t%d\t%d\t"), e.iSecsMs, e.iPartial, e.iTime, e.iDurMs, e.iLoudCb);
        HBufC8* f = CnvUtfConverter::ConvertFromUnicodeToUtf8L(e.iFile);
        CleanupStack::PushL(f);
        TInt need = id8.Length() + nums.Length() + f->Length() + 3;
        if (out.Length() + need > out.MaxLength()) out.ReAllocL(out.MaxLength() * 2 + need);
        out.Append(id8);
        out.Append(nums);
        out.Append(*f);
        out.Append('\n');
        CleanupStack::PopAndDestroy();
    }
    RFile f;
    User::LeaveIfError(f.Replace(iFs, iIndex, EFileWrite));
    CleanupClosePushL(f);
    User::LeaveIfError(f.Write(out));
    CleanupStack::PopAndDestroy(2);
}

void CCache::LoadL()
{
    iEntries.Reset();
    RFile f;
    if (f.Open(iFs, iIndex, EFileRead | EFileShareAny) != KErrNone) return;
    CleanupClosePushL(f);
    TInt size = 0;
    f.Size(size);
    if (size <= 0 || size > 512 * 1024) { CleanupStack::PopAndDestroy(); return; }
    HBufC8* buf = HBufC8::NewLC(size);
    TPtr8 p = buf->Des();
    User::LeaveIfError(f.Read(p));
    TInt pos = 0;
    while (pos < buf->Length()) {
        TPtrC8 rest = buf->Mid(pos);
        TInt nl = rest.Locate('\n');
        TPtrC8 line = (nl < 0) ? rest : rest.Left(nl);
        pos += (nl < 0) ? rest.Length() : nl + 1;
        TPtrC8 fld[7];
        TInt nf = 0;
        TPtrC8 r = line;
        while (nf < 7) {
            TInt t = r.Locate('\t');
            if (t < 0) { fld[nf++].Set(r); break; }
            fld[nf++].Set(r.Left(t));
            r.Set(r.Mid(t + 1));
        }
        if (nf < 7 || fld[0].Length() == 0) continue;
        TCacheEntry e;
        e.iId.Copy(fld[0].Left(e.iId.MaxLength()));
        TInt v[5];
        for (TInt k = 0; k < 5; k++) {
            TLex8 lex(fld[k + 1]);
            if (lex.Val(v[k]) != KErrNone) v[k] = 0;
        }
        e.iSecsMs = v[0]; e.iPartial = v[1]; e.iTime = v[2]; e.iDurMs = v[3]; e.iLoudCb = v[4];
        if (fld[6].Length() > 0) {
            HBufC* u = CnvUtfConverter::ConvertToUnicodeFromUtf8L(fld[6]);
            e.iFile.Copy(u->Left(e.iFile.MaxLength()));
            delete u;
        }
        User::LeaveIfError(iEntries.Append(e));
    }
    CleanupStack::PopAndDestroy(2);
}
