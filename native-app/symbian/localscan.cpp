#include "localscan.h"
#include "textconv.h"
#include "id3.h"
#include "log.h"
#include <stdio.h>
#include <stdlib.h>

static const TInt KId3Read = 65536 + 16;

static TBool IsMusicExt(const TDesC& aName)
{
    TInt dot = aName.LocateReverse('.');
    if (dot < 0) return EFalse;
    TPtrC e = aName.Mid(dot);
    return e.CompareF(_L(".mp3")) == 0 || e.CompareF(_L(".aac")) == 0 || e.CompareF(_L(".m4a")) == 0 ||
           e.CompareF(_L(".mp4")) == 0 || e.CompareF(_L(".wma")) == 0 || e.CompareF(_L(".amr")) == 0 ||
           e.CompareF(_L(".wav")) == 0 || e.CompareF(_L(".mid")) == 0;
}

static TBool SkipDir(const TDesC& aName)
{
    if (aName.Length() == 0 || aName[0] == '.') return ETrue;
    return aName.CompareF(_L("private")) == 0 || aName.CompareF(_L("sys")) == 0 ||
           aName.CompareF(_L("system")) == 0 || aName.CompareF(_L("resource")) == 0 ||
           aName.CompareF(_L("data")) == 0 || aName.CompareF(_L("predefgallery")) == 0 ||
           aName.CompareF(_L("attachments")) == 0 || aName.CompareF(_L("cities")) == 0 ||
           aName.CompareF(_L("lifeblog")) == 0 || aName.CompareF(_L("symbigram")) == 0;
}

CLocalScan* CLocalScan::NewL(RFs& aFs, const TDesC& aIndexFile, MLocalScanObserver* aObs)
{
    CLocalScan* s = new (ELeave) CLocalScan(aFs, aObs);
    s->iIndexFile.Copy(aIndexFile);
    return s;
}

CLocalScan::~CLocalScan()
{
    delete iIdle;
    iSongs.ResetAndDestroy();
    iOld.ResetAndDestroy();
    iTodo.ResetAndDestroy();
    iSeen.ResetAndDestroy();
}

void CLocalScan::ToItem(TInt aI, TQItem& aOut) const
{
    const CLocalSong& s = *iSongs[aI];
    aOut = TQItem();
    aOut.iId.Copy(s.iId);
    if (s.iTitle) aOut.iTitle.Copy(s.iTitle->Left(aOut.iTitle.MaxLength()));
    if (s.iArtist) aOut.iArtist.Copy(s.iArtist->Left(aOut.iArtist.MaxLength()));
    if (s.iAlbum) aOut.iAlbum.Copy(s.iAlbum->Left(aOut.iAlbum.MaxLength()));
    if (s.iPath) aOut.iPath.Copy(s.iPath->Left(aOut.iPath.MaxLength()));
    aOut.iThumb.Copy(s.iId);                               // "loc:xxxxxxxx": the cover is cut out of the file on demand
    aOut.iKind = EQSong;
}

const CLocalSong* CLocalScan::FindId(const TDesC& aId) const
{
    for (TInt i = 0; i < iSongs.Count(); i++) if (iSongs[i]->iId == aId) return iSongs[i];
    return NULL;
}

// ------------------------------------------------------------------ index file
// one line per song: path \t size \t mtime \t title \t artist \t album   (UTF-8)
void CLocalScan::SaveIndex()
{
    RFile f;
    if (f.Replace(iFs, iIndexFile, EFileWrite) != KErrNone) return;
    yt::Str buf;
    for (TInt i = 0; i < iSongs.Count(); i++) {
        const CLocalSong& s = *iSongs[i];
        buf += tc::ToUtf8(*s.iPath); buf += '\t';
        char n[40];
        sprintf(n, "%d\t%d\t", s.iSize, s.iMtime);
        buf += n;
        buf += tc::ToUtf8(*s.iTitle); buf += '\t';
        buf += tc::ToUtf8(*s.iArtist); buf += '\t';
        buf += tc::ToUtf8(*s.iAlbum); buf += '\n';
        if (buf.size() > 8192 || i == iSongs.Count() - 1) {
            if (f.Write(tc::Ptr8(buf)) != KErrNone) break;
            buf.clear();
        }
    }
    f.Close();
}

static void SplitTabs(const yt::Str& aLine, yt::Vec<yt::Str>& aOut)
{
    size_t a = 0;
    for (;;) {
        size_t t = aLine.find('\t', a);
        if (t == yt::Str::npos) { aOut.push_back(aLine.substr(a)); break; }
        aOut.push_back(aLine.substr(a, t - a));
        a = t + 1;
    }
}

static HBufC* U16(const yt::Str& s) { HBufC* h = NULL; TRAP_IGNORE(h = tc::ToUtf16L(s)); return h; }   // NULL on OOM: callers check

TInt CLocalScan::LoadIndex()
{
    RFile f;
    TInt e = f.Open(iFs, iIndexFile, EFileRead | EFileShareAny);
    if (e != KErrNone) return KErrNotFound;
    TInt size = 0;
    f.Size(size);
    HBufC8* h = size > 0 ? HBufC8::New(size) : NULL;
    if (!h) { f.Close(); return KErrNotFound; }
    TPtr8 p = h->Des();
    f.Read(p);
    f.Close();
    iSongs.ResetAndDestroy();
    TInt pos = 0;
    while (pos < p.Length()) {
        TPtrC8 rest = p.Mid(pos);
        TInt nl = rest.Locate('\n');
        TPtrC8 line = nl < 0 ? rest : rest.Left(nl);
        pos += nl < 0 ? rest.Length() : nl + 1;
        yt::Vec<yt::Str> f6;
        SplitTabs(tc::Str8(line), f6);
        if (f6.size() < 6) continue;
        CLocalSong* s = new CLocalSong;
        if (!s) break;
        s->iPath = U16(f6[0]); s->iTitle = U16(f6[3]); s->iArtist = U16(f6[4]); s->iAlbum = U16(f6[5]);
        s->iSize = atoi(f6[1].c_str()); s->iMtime = atoi(f6[2].c_str());
        yt::Str id = yt::MakeId(f6[0]);
        tc::ToUtf16(id, s->iId);
        if (!s->iPath || !s->iTitle || !s->iArtist || !s->iAlbum || iSongs.Append(s) != KErrNone) delete s;
    }
    delete h;
    return KErrNone;
}

// ------------------------------------------------------------------ scan
CLocalSong* CLocalScan::FindOld(const TDesC& aPath)
{
    for (TInt i = 0; i < iOld.Count(); i++) if (iOld[i]->iPath->Compare(aPath) == 0) return iOld[i];
    return NULL;
}

void CLocalScan::StartL(const RPointerArray<HBufC>& aDirs)
{
    Cancel();
    // the previous list is the cache for this scan
    iOld.ResetAndDestroy();
    for (TInt i = 0; i < iSongs.Count(); i++) iOld.Append(iSongs[i]);
    iSongs.Reset();
    iTodo.ResetAndDestroy();
    iSeen.ResetAndDestroy();
    for (TInt i = 0; i < aDirs.Count(); i++) {
        HBufC* d = aDirs[i]->AllocLC();
        TPtr dp = d->Des();
        if (dp.Length() && dp[dp.Length() - 1] != '\\') {
            d = d->ReAllocL(d->Length() + 1);
            CleanupStack::Pop();
            CleanupStack::PushL(d);
            d->Des().Append('\\');
        }
        User::LeaveIfError(iTodo.Append(d));
        CleanupStack::Pop();
    }
    iIdle = CIdle::NewL(CActive::EPriorityIdle);
    iIdle->Start(TCallBack(IdleCb, this));
}

void CLocalScan::Cancel()
{
    delete iIdle; iIdle = NULL;
    iTodo.ResetAndDestroy();
    // an interrupted scan leaves the partial list; the old entries are kept in it only if rescanned
    iOld.ResetAndDestroy();
}

TInt CLocalScan::IdleCb(TAny* aPtr) { return ((CLocalScan*)aPtr)->Step(); }

TInt CLocalScan::Step()
{
    if (iTodo.Count() == 0 || iSongs.Count() >= KMaxFiles) { Finish(KErrNone); return 0; }
    HBufC* d = iTodo[0];
    iTodo.Remove(0);
    TBool seen = EFalse;
    for (TInt i = 0; i < iSeen.Count(); i++) if (iSeen[i]->CompareF(*d) == 0) seen = ETrue;
    if (!seen) {
        iSeen.Append(d);          // owned by iSeen from here
        ScanDir(*d);
        if (iObs) iObs->LocalScanProgress(iSongs.Count());
    } else delete d;
    return 1;     // call again
}

void CLocalScan::ScanDir(const TDesC& aDir)
{
    CDir* files = NULL;
    CDir* dirs = NULL;
    if (iFs.GetDir(aDir, KEntryAttNormal, ESortByName, files, dirs) != KErrNone) { delete files; delete dirs; return; }
    if (dirs) {
        for (TInt i = 0; i < dirs->Count(); i++) {
            const TEntry& e = (*dirs)[i];
            if (SkipDir(e.iName)) continue;
            HBufC* p = HBufC::New(aDir.Length() + e.iName.Length() + 1);
            if (!p) break;
            p->Des().Copy(aDir);
            p->Des().Append(e.iName);
            p->Des().Append('\\');
            if (iTodo.Append(p) != KErrNone) delete p;
        }
    }
    if (files) {
        for (TInt i = 0; i < files->Count() && iSongs.Count() < KMaxFiles; i++) {
            const TEntry& e = (*files)[i];
            if (e.iName.Length() && e.iName[0] != '.' && IsMusicExt(e.iName)) AddFile(aDir, e);
        }
    }
    delete files;
    delete dirs;
}

void CLocalScan::AddFile(const TDesC& aDir, const TEntry& aEntry)
{
    TFileName path(aDir);
    path.Append(aEntry.iName);
    TTime epoch(TDateTime(2000, EJanuary, 0, 0, 0, 0, 0));
    TTimeIntervalSeconds secs;
    aEntry.iModified.SecondsFrom(epoch, secs);
    CLocalSong* old = FindOld(path);
    CLocalSong* s = NULL;
    if (old && old->iSize == aEntry.iSize && old->iMtime == secs.Int()) {
        s = old;
        for (TInt i = 0; i < iOld.Count(); i++) if (iOld[i] == old) { iOld.Remove(i); break; }
        if (iSongs.Append(s) != KErrNone) delete s;
        return;
    }
    s = new CLocalSong;
    if (!s) return;
    yt::Str path8 = tc::ToUtf8(path);
    yt::Tags tg;
    if (path.Length() > 4 && path.Right(4).CompareF(_L(".mp3")) == 0) {
        RFile f;
        if (f.Open(iFs, path, EFileRead | EFileShareAny) == KErrNone) {
            HBufC8* b = HBufC8::New(KId3Read);
            if (b) {
                TPtr8 bp = b->Des();
                if (f.Read(bp) == KErrNone && bp.Length() >= 10 && bp[0] == 'I' && bp[1] == 'D' && bp[2] == '3')
                    yt::ReadTagsV2(bp.Ptr(), (size_t)bp.Length(), tg);
                if (tg.title.empty() && tg.artist.empty() && aEntry.iSize > 128) {
                    TInt pos = aEntry.iSize - 128;
                    TBuf8<128> t;
                    if (f.Seek(ESeekStart, pos) == KErrNone && f.Read(t) == KErrNone && t.Length() == 128)
                        yt::ReadTagsV1(t.Ptr(), tg);
                }
                delete b;
            }
            f.Close();
        }
    }
    yt::Str na, nt;
    yt::NameParts(tc::ToUtf8(aEntry.iName), na, nt);
    yt::Str title = tg.title.empty() ? nt : tg.title;
    yt::Str artist = tg.artist.empty() ? na : tg.artist;
    if (artist.empty()) {
        // parent folder name as the artist, except generic ones
        TPtrC d = aDir.Left(aDir.Length() - 1);
        TInt sl = d.LocateReverse('\\');
        TPtrC parent = sl >= 0 ? d.Mid(sl + 1) : d;
        if (parent.Length() > 2 && parent.CompareF(_L("Music")) != 0 && parent.CompareF(_L("Sounds")) != 0 &&
            parent.CompareF(_L("Digital")) != 0 && parent.CompareF(_L("Songs")) != 0)
            artist = tc::ToUtf8(parent);
    }
    if (artist.empty()) artist = "Unknown artist";
    s->iPath = path.Alloc();
    s->iTitle = U16(title); s->iArtist = U16(artist); s->iAlbum = U16(tg.album);
    s->iSize = aEntry.iSize; s->iMtime = secs.Int();
    tc::ToUtf16(yt::MakeId(path8), s->iId);
    if (!s->iPath || !s->iTitle || !s->iArtist || !s->iAlbum || iSongs.Append(s) != KErrNone) delete s;
}

static TInt SongCmp(const CLocalSong& a, const CLocalSong& b)
{
    TInt r = a.iTitle->CompareC(*b.iTitle);
    return r ? r : a.iArtist->CompareC(*b.iArtist);
}

void CLocalScan::SortSongs()
{
    iSongs.Sort(TLinearOrder<CLocalSong>(SongCmp));
}

void CLocalScan::Finish(TInt aErr)
{
    delete iIdle; iIdle = NULL;
    iTodo.ResetAndDestroy();
    iSeen.ResetAndDestroy();
    iOld.ResetAndDestroy();
    SortSongs();
    SaveIndex();
    LogF("local scan: %d songs", iSongs.Count());
    if (iObs) iObs->LocalScanDone(aErr);
}

// ------------------------------------------------------------------ folder helpers
void CLocalScan::ListDrives(RFs& aFs, RPointerArray<HBufC>& aOut)
{
    TDriveList dl;
    if (aFs.DriveList(dl) != KErrNone) return;
    for (TInt d = 0; d < KMaxDrives; d++) {
        if (!dl[d]) continue;
        TChar c;
        aFs.DriveToChar(d, c);
        TUint ch = (TUint)c;
        if (ch != 'C' && ch != 'E' && ch != 'F' && ch != 'D') continue;
        TVolumeInfo vi;
        if (aFs.Volume(vi, d) != KErrNone) continue;
        TBuf<4> n;
        n.Append(TChar(ch));
        n.Append(_L(":\\"));
        HBufC* h = n.Alloc();
        if (h && aOut.Append(h) != KErrNone) delete h;
    }
}

void CLocalScan::ListFolders(RFs& aFs, const TDesC& aPath, RPointerArray<HBufC>& aNames)
{
    CDir* files = NULL;
    CDir* dirs = NULL;
    if (aFs.GetDir(aPath, KEntryAttNormal, ESortByName, files, dirs) == KErrNone && dirs) {
        for (TInt i = 0; i < dirs->Count(); i++) {
            const TEntry& e = (*dirs)[i];
            if (e.iName.Length() && e.iName[0] != '.') {
                HBufC* h = e.iName.Alloc();
                if (h && aNames.Append(h) != KErrNone) delete h;
            }
        }
    }
    delete files;
    delete dirs;
}

TBool CLocalScan::ParentOf(const TDesC& aPath, TDes& aParent)
{
    TPtrC p(aPath);
    if (p.Length() && p[p.Length() - 1] == '\\') p.Set(p.Left(p.Length() - 1));
    TInt sl = p.LocateReverse('\\');
    if (sl < 0) return EFalse;
    aParent.Copy(p.Left(sl + 1));
    return ETrue;
}

// ---- embedded cover art
static TUint32 SyncSafe(const TUint8* p) { return ((TUint32)(p[0] & 0x7F) << 21) | ((TUint32)(p[1] & 0x7F) << 14) | ((TUint32)(p[2] & 0x7F) << 7) | (p[3] & 0x7F); }

TBool CLocalScan::ExtractCover(RFs& aFs, const TDesC& aSong, const TDesC& aOut)
{
    RFile f;
    if (f.Open(aFs, aSong, EFileRead | EFileShareAny) != KErrNone) return EFalse;
    TBuf8<10> hd;
    if (f.Read(hd) != KErrNone || hd.Length() != 10 || hd.Left(3) != _L8("ID3")) { f.Close(); return EFalse; }
    TInt ver = hd[3];
    TUint32 size = SyncSafe(hd.Ptr() + 6);
    if ((ver < 2 || ver > 4) || (hd[5] & 0x80) || size < 20 || size > 1500000) { f.Close(); return EFalse; }
    HBufC8* body = HBufC8::New((TInt)size);
    if (!body) { f.Close(); return EFalse; }
    TPtr8 bp = body->Des();
    TInt rerr = f.Read(bp, (TInt)size);
    f.Close();
    if (rerr != KErrNone) { delete body; return EFalse; }
    const TUint8* b = bp.Ptr();
    TInt n = bp.Length(), pos = 0;
    if ((hd[5] & 0x40) && ver >= 3 && n >= 4)           // extended header
        pos = (ver == 4) ? (TInt)SyncSafe(b) : (TInt)(((TUint32)b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3]) + 4;
    TInt hl = ver == 2 ? 6 : 10;
    TBool ok = EFalse;
    while (!ok && pos + hl <= n && b[pos] != 0)
    {
        TUint32 fs;
        if (ver == 2) fs = ((TUint32)b[pos + 3] << 16) | (b[pos + 4] << 8) | b[pos + 5];
        else if (ver == 3) fs = ((TUint32)b[pos + 4] << 24) | (b[pos + 5] << 16) | (b[pos + 6] << 8) | b[pos + 7];
        else fs = SyncSafe(b + pos + 4);
        TInt start = pos + hl;
        if (fs > (TUint32)(n - start)) break;
        TBool pic = (ver == 2) ? (b[pos] == 'P' && b[pos + 1] == 'I' && b[pos + 2] == 'C')
                               : (b[pos] == 'A' && b[pos + 1] == 'P' && b[pos + 2] == 'I' && b[pos + 3] == 'C');
        pos = start + (TInt)fs;
        if (!pic || fs < 8) continue;
        TInt q = start, end = start + (TInt)fs;
        TInt enc = b[q++];
        if (ver == 2) q += 3;
        else { while (q < end && b[q] != 0) q++; q++; }        // mime
        q++;                                                    // picture type
        if (enc == 1 || enc == 2) { while (q + 1 < end && !(b[q] == 0 && b[q + 1] == 0)) q += 2; q += 2; }
        else { while (q < end && b[q] != 0) q++; q++; }          // description
        if (q + 8 > end) continue;
        TBool jpg = b[q] == 0xFF && b[q + 1] == 0xD8, png = b[q] == 0x89 && b[q + 1] == 'P';
        if (!jpg && !png) continue;
        RFile o;
        if (o.Replace(aFs, aOut, EFileWrite) != KErrNone) break;
        TInt werr = o.Write(TPtrC8(b + q, end - q));
        o.Close();
        if (werr == KErrNone) ok = ETrue; else aFs.Delete(aOut);
    }
    delete body;
    return ok;
}
