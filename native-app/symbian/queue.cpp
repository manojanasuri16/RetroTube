#include "queue.h"
#include <utf.h>
#include <e32math.h>

static void AppendL(RQItemArray& a, const TQItem& it)
{
    User::LeaveIfError(a.Append(it));
}

CQueue* CQueue::NewL() { return new (ELeave) CQueue; }

CQueue::~CQueue()
{
    iItems.Close();
    iOrig.Close();
}

const TQItem* CQueue::Current() const
{
    if (iIndex >= 0 && iIndex < iItems.Count()) return &iItems[iIndex];
    return NULL;
}

TInt CQueue::CycleRepeat()
{
    iRepeat = (iRepeat + 1) % 3;
    return iRepeat;
}

TBool CQueue::HasId(const TDesC& aId) const
{
    for (TInt i = 0; i < iItems.Count(); i++)
        if (iItems[i].iId == aId) return ETrue;
    return EFalse;
}

// Fisher-Yates over aA[aFrom..end)
void CQueue::ShuffleRange(RQItemArray& aA, TInt aFrom)
{
    for (TInt i = aA.Count() - 1; i > aFrom; i--) {
        TInt j = aFrom + (TInt)(Math::Random() % (TUint32)(i - aFrom + 1));
        if (j != i) {
            TQItem t = aA[i];
            aA[i] = aA[j];
            aA[j] = t;
        }
    }
}

TInt CQueue::SetItemsL(const RQItemArray& aItems, TInt aIndex)
{
    RQItemArray fresh;
    CleanupClosePushL(fresh);
    TInt want = -1, n = 0;
    for (TInt i = 0; i < aItems.Count(); i++) {
        if (aItems[i].iId.Length() == 0) continue;
        if (i == aIndex) want = n;
        AppendL(fresh, aItems[i]);
        n++;
    }
    if (n == 0) { CleanupStack::PopAndDestroy(); return -1; }
    if (want < 0) want = (aIndex < 0) ? 0 : (n - 1 < aIndex ? n - 1 : 0);
    iItems.Close();
    iOrig.Close();
    for (TInt i = 0; i < n; i++) AppendL(iItems, fresh[i]);
    CleanupStack::PopAndDestroy();
    if (iShuffle) {
        for (TInt i = 0; i < n; i++) AppendL(iOrig, iItems[i]);
        TQItem cur = iItems[want];
        iItems.Remove(want);
        ShuffleRange(iItems, 0);
        User::LeaveIfError(iItems.Insert(cur, 0));
        want = 0;
    }
    iIndex = want;
    return iIndex;
}

void CQueue::AddNextL(const TQItem& aItem)
{
    if (iItems.Count() == 0) { iItems.Reset(); AppendL(iItems, aItem); iIndex = 0; return; }
    User::LeaveIfError(iItems.Insert(aItem, iIndex + 1));
    if (iShuffle) AppendL(iOrig, aItem);
}

void CQueue::AddLastL(const TQItem& aItem)
{
    AppendL(iItems, aItem);
    if (iShuffle) AppendL(iOrig, aItem);
    if (iIndex < 0) iIndex = 0;
}

void CQueue::SetTailL(const RQItemArray& aItems)
{
    const TQItem* cur = Current();
    TInt keep = iIndex + 1;
    if (keep > iItems.Count()) keep = iItems.Count();
    while (iItems.Count() > keep) iItems.Remove(iItems.Count() - 1);
    for (TInt i = 0; i < aItems.Count(); i++) {
        if (cur && aItems[i].iId == cur->iId) continue;
        AppendL(iItems, aItems[i]);
    }
}

TInt CQueue::AppendNewL(const RQItemArray& aItems)
{
    TInt n = 0;
    for (TInt i = 0; i < aItems.Count(); i++) {
        if (aItems[i].iId.Length() == 0 || HasId(aItems[i].iId)) continue;
        AppendL(iItems, aItems[i]);
        if (iShuffle) AppendL(iOrig, aItems[i]);
        n++;
    }
    return n;
}

TBool CQueue::Remove(TInt aI)
{
    if (aI < 0 || aI >= iItems.Count() || aI == iIndex) return EFalse;
    TBuf<24> id = iItems[aI].iId;
    iItems.Remove(aI);
    if (aI < iIndex) iIndex--;
    if (iShuffle) {
        for (TInt k = 0; k < iOrig.Count(); k++)
            if (iOrig[k].iId == id) { iOrig.Remove(k); break; }
    }
    return ETrue;
}

TBool CQueue::Move(TInt aI, TInt aD)
{
    TInt j = aI + aD;
    if (aI < 0 || aI >= iItems.Count() || j < 0 || j >= iItems.Count()) return EFalse;
    TQItem t = iItems[aI];
    iItems[aI] = iItems[j];
    iItems[j] = t;
    if (iIndex == aI) iIndex = j;
    else if (iIndex == j) iIndex = aI;
    return ETrue;
}

void CQueue::SetShuffleL(TBool aOn)
{
    if (aOn && !iShuffle) {
        iOrig.Close();
        for (TInt i = 0; i < iItems.Count(); i++) AppendL(iOrig, iItems[i]);
        ShuffleRange(iItems, iIndex + 1);
        iShuffle = ETrue;
    } else if (!aOn && iShuffle) {
        TBuf<24> curId;
        if (Current()) curId = Current()->iId;
        RQItemArray q;
        CleanupClosePushL(q);
        for (TInt i = 0; i < iOrig.Count(); i++) AppendL(q, iOrig[i]);
        for (TInt i = 0; i < iItems.Count(); i++) {      // items added while shuffled
            TBool found = EFalse;
            for (TInt k = 0; k < iOrig.Count() && !found; k++)
                found = (iOrig[k].iId == iItems[i].iId);
            if (!found) AppendL(q, iItems[i]);
        }
        iItems.Close();
        for (TInt i = 0; i < q.Count(); i++) AppendL(iItems, q[i]);
        CleanupStack::PopAndDestroy();
        for (TInt i = 0; i < iItems.Count(); i++)
            if (iItems[i].iId == curId) { iIndex = i; break; }
        iOrig.Close();
        iShuffle = EFalse;
    }
}

// ---------------------------------------------------------------- persistence
static void PutField(RBuf8& aOut, const TDesC& aField)
{
    TBuf<256> clean;
    clean.Copy(aField.Left(clean.MaxLength()));
    for (TInt i = 0; i < clean.Length(); i++)
        if (clean[i] == '\t' || clean[i] == '\n' || clean[i] == '\r') clean[i] = ' ';
    HBufC8* u = CnvUtfConverter::ConvertFromUnicodeToUtf8L(clean);
    CleanupStack::PushL(u);
    if (aOut.Length() + u->Length() + 2 > aOut.MaxLength())
        aOut.ReAllocL(aOut.MaxLength() * 2 + u->Length() + 16);
    aOut.Append(*u);
    aOut.Append('\t');
    CleanupStack::PopAndDestroy();
}

void TItemFile::SaveL(RFs& aFs, const TDesC& aPath, const RQItemArray& aItems)
{
    RBuf8 out;
    out.CreateL(4096);
    CleanupClosePushL(out);
    for (TInt i = 0; i < aItems.Count(); i++) {
        const TQItem& it = aItems[i];
        PutField(out, it.iId);
        PutField(out, it.iTitle);
        PutField(out, it.iArtist);
        PutField(out, it.iAlbum);
        TBuf<192> th;
        th.Copy(it.iThumb);
        PutField(out, th);
        TBuf<16> n;
        n.Num(it.iDurSecs);
        PutField(out, n);
        PutField(out, it.iPath);
        n.Num(it.iKind);
        if (out.Length() + 24 > out.MaxLength()) out.ReAllocL(out.MaxLength() * 2);
        TBuf8<16> n8;
        n8.Copy(n);
        out.Append(n8);
        out.Append('\n');
    }
    RFile f;
    User::LeaveIfError(f.Replace(aFs, aPath, EFileWrite));
    CleanupClosePushL(f);
    User::LeaveIfError(f.Write(out));
    CleanupStack::PopAndDestroy(2);
}

static void FieldFromUtf8L(const TDesC8& aIn, TDes& aOut)
{
    HBufC* u = CnvUtfConverter::ConvertToUnicodeFromUtf8L(aIn);
    aOut.Copy(u->Left(aOut.MaxLength()));
    delete u;
}

static TInt NumFrom(const TDesC8& aS)
{
    TLex8 lex(aS);
    TInt v = 0;
    if (lex.Val(v) != KErrNone) v = 0;
    return v;
}

void TItemFile::LoadL(RFs& aFs, const TDesC& aPath, RQItemArray& aOut)
{
    aOut.Reset();
    RFile f;
    if (f.Open(aFs, aPath, EFileRead | EFileShareAny) != KErrNone) return;
    CleanupClosePushL(f);
    TInt size = 0;
    f.Size(size);
    if (size <= 0 || size > 2 * 1024 * 1024) { CleanupStack::PopAndDestroy(); return; }
    HBufC8* buf = HBufC8::NewLC(size);
    TPtr8 p = buf->Des();
    User::LeaveIfError(f.Read(p));
    TInt pos = 0;
    while (pos < buf->Length()) {
        TPtrC8 rest = buf->Mid(pos);
        TInt nl = rest.Locate('\n');
        TPtrC8 line = (nl < 0) ? rest : rest.Left(nl);
        pos += (nl < 0) ? rest.Length() : nl + 1;
        TPtrC8 fld[8];
        TInt nf = 0;
        TPtrC8 r = line;
        while (nf < 8) {
            TInt t = r.Locate('\t');
            if (t < 0) { fld[nf++].Set(r); break; }
            fld[nf++].Set(r.Left(t));
            r.Set(r.Mid(t + 1));
        }
        if (nf < 8 || fld[0].Length() == 0) continue;
        TQItem it;
        FieldFromUtf8L(fld[0], it.iId);
        FieldFromUtf8L(fld[1], it.iTitle);
        FieldFromUtf8L(fld[2], it.iArtist);
        FieldFromUtf8L(fld[3], it.iAlbum);
        it.iThumb.Copy(fld[4].Left(it.iThumb.MaxLength()));
        it.iDurSecs = NumFrom(fld[5]);
        FieldFromUtf8L(fld[6], it.iPath);
        it.iKind = NumFrom(fld[7]);
        User::LeaveIfError(aOut.Append(it));
    }
    CleanupStack::PopAndDestroy(2);
}

// ---------------------------------------------------------------- history
CHistory* CHistory::NewL(RFs& aFs, const TDesC& aPath, TInt aMax)
{
    CHistory* h = new (ELeave) CHistory(aFs, aMax);
    CleanupStack::PushL(h);
    h->iPath.Copy(aPath);
    TRAPD(e, TItemFile::LoadL(aFs, aPath, h->iItems));
    if (e != KErrNone) h->iItems.Reset();
    CleanupStack::Pop();
    return h;
}

CHistory::~CHistory() { iItems.Close(); }

void CHistory::AddL(const TQItem& aItem)
{
    if (aItem.iId.Length() == 0) return;
    for (TInt i = 0; i < iItems.Count(); i++)
        if (iItems[i].iId == aItem.iId) { iItems.Remove(i); break; }
    User::LeaveIfError(iItems.Insert(aItem, 0));
    while (iItems.Count() > iMax) iItems.Remove(iItems.Count() - 1);
    TItemFile::SaveL(iFs, iPath, iItems);
}

void CHistory::ClearL()
{
    iItems.Reset();
    TItemFile::SaveL(iFs, iPath, iItems);
}
