#include "scrobble.h"
#include "textconv.h"
#include "json.h"
#include "log.h"
#include <stdio.h>

static const char* const KApi = "https://api.listenbrainz.org/1/submit-listens";
static const TInt KMaxQueue = 500;
static const TInt KBatch = 20;
static const TInt KRetrySecs = 120;
enum { ETagNow = 1, ETagBatch = 2 };

CScrobbler* CScrobbler::NewL(CNetHub& aHub, RFs& aFs, CSettings& aSettings, const TDesC& aDir, const TDesC8& aVersion)
{
    __ASSERT_COMPILE(sizeof(TListen) < 640);     // RArray<T> panics USER 129 otherwise
    CScrobbler* s = new (ELeave) CScrobbler(aHub, aFs, aSettings);
    CleanupStack::PushL(s);
    s->iVersion = tc::Str8(aVersion);
    s->iFile.Copy(aDir);
    if (s->iFile.Length() == 0 || s->iFile[s->iFile.Length() - 1] != '\\') s->iFile.Append('\\');
    s->iFile.Append(_L("listens.txt"));
    s->iStarted = 0; s->iPlayedMs = 0; s->iLastPos = 0; s->iSent = 0; s->iBusy = 0; s->iBatch = 0;
    s->iWaitUntil = 0; s->iHaveLast = EFalse; s->iTagNext = 0;
    s->LoadL();
    CleanupStack::Pop();
    return s;
}

CScrobbler::~CScrobbler()
{
    iHub.CancelClient(*this);
    iQueue.Close();
}

TBool CScrobbler::Enabled() const
{
    return !iSet.iLbToken.empty() && iSet.iLbToken != iBadToken;
}

// file: at \t id \t durMs \t artist \t title   (UTF-8)
void CScrobbler::LoadL()
{
    RFile f;
    if (f.Open(iFs, iFile, EFileRead | EFileShareAny) != KErrNone) return;
    TInt size = 0;
    f.Size(size);
    HBufC8* h = size > 0 ? HBufC8::New(size) : NULL;
    if (h) {
        TPtr8 p = h->Des();
        f.Read(p);
        TInt pos = 0;
        while (pos < p.Length()) {
            TPtrC8 rest = p.Mid(pos);
            TInt nl = rest.Locate('\n');
            TPtrC8 line = nl < 0 ? rest : rest.Left(nl);
            pos += nl < 0 ? rest.Length() : nl + 1;
            TInt t[4], n = 0, a = 0;
            for (TInt i = 0; i <= line.Length() && n < 4; i++)
                if (i == line.Length() || line[i] == '\t') { t[n++] = i; }
            if (n < 4 || t[3] >= line.Length()) continue;   // malformed: Mid() past the end would panic
            (void)a;
            TListen l;
            TLex8 lx(line.Left(t[0]));
            lx.Val(l.iAt);
            l.iId.Copy(line.Mid(t[0] + 1, t[1] - t[0] - 1).Left(24));
            TLex8 ld(line.Mid(t[1] + 1, t[2] - t[1] - 1));
            ld.Val(l.iDurMs);
            tc::ToUtf16((const char*)line.Mid(t[2] + 1, t[3] - t[2] - 1).Ptr(), t[3] - t[2] - 1, l.iArtist);
            tc::ToUtf16((const char*)line.Mid(t[3] + 1).Ptr(), line.Length() - t[3] - 1, l.iTitle);
            iQueue.Append(l);
        }
        delete h;
    }
    f.Close();
}

void CScrobbler::Save()
{
    RFile f;
    if (f.Replace(iFs, iFile, EFileWrite) != KErrNone) return;
    for (TInt i = 0; i < iQueue.Count(); i++) {
        const TListen& l = iQueue[i];
        yt::Str s;
        char n[48];
        TBuf8<24> id;
        id.Copy(l.iId);
        id.Append(TChar(0));
        sprintf(n, "%d\t", l.iAt);
        s += n; s += (const char*)id.Ptr();
        sprintf(n, "\t%d\t", l.iDurMs);
        s += n; s += tc::ToUtf8(l.iArtist); s += '\t'; s += tc::ToUtf8(l.iTitle); s += '\n';
        f.Write(tc::Ptr8(s));
    }
    f.Close();
}

static yt::Str Q(const yt::Str& s) { return yt::JsonQuote(s); }

yt::Str CScrobbler::Meta(const TQItem& aItem, TInt aDurMs, const char*, TInt, TBool)
{
    yt::Str artist = tc::ToUtf8(aItem.iArtist);
    yt::Str title = tc::ToUtf8(aItem.iTitle);
    TBuf8<24> id;
    id.Copy(aItem.iId);
    yt::Str ids = tc::Str8(id);
    yt::Str m = "{\"artist_name\":" + Q(artist) + ",\"track_name\":" + Q(title) + ",\"additional_info\":{";
    m += "\"media_player\":\"RetroTube\",\"submission_client\":\"RetroTube\",\"submission_client_version\":" + Q(iVersion);
    m += ",\"music_service\":\"music.youtube.com\",\"origin_url\":" + Q("https://music.youtube.com/watch?v=" + ids);
    if (aDurMs > 0) { char n[24]; sprintf(n, ",\"duration_ms\":%d", aDurMs); m += n; }
    m += "}}";
    return m;
}

yt::Str CScrobbler::ListenJson(const TListen& aL)
{
    TQItem it;
    it.iId = aL.iId; it.iArtist = aL.iArtist; it.iTitle = aL.iTitle;
    char n[32];
    sprintf(n, "%d", aL.iAt);
    return yt::Str("{\"listened_at\":") + n + ",\"track_metadata\":" + Meta(it, aL.iDurMs, "", 0, ETrue) + "}";
}

void CScrobbler::Send(const yt::Str& aKind, const yt::Str& aPayload, TInt aTag)
{
    yt::Str hdr = "Authorization: Token " + iSet.iLbToken + "\r\nContent-Type: application/json\r\nUser-Agent: RetroTube";
    yt::Str body = "{\"listen_type\":" + Q(aKind) + ",\"payload\":" + aPayload + "}";
    if (iHub.Post(*this, aTag, KApi, hdr, body, KNetPrioPrefetch) <= 0) {
        if (aTag == ETagBatch) iBusy = 0;
    }
}

void CScrobbler::NowPlaying(const TQItem& aItem)
{
    if (!Enabled()) return;
    Send("playing_now", "[{\"track_metadata\":" + Meta(aItem, 0, "", 0, EFalse) + "}]", ETagNow);
}

void CScrobbler::AddListen(const TQItem& aItem, TInt aAt, TInt aDurMs)
{
    if (iSet.iLbToken.empty()) return;
    TListen l;
    l.iAt = aAt; l.iId.Copy(aItem.iId.Left(24)); l.iDurMs = aDurMs;
    l.iArtist.Copy(aItem.iArtist.Left(128)); l.iTitle.Copy(aItem.iTitle.Left(128));
    for (TInt i = 0; i < l.iArtist.Length(); i++) if (l.iArtist[i] < 32) l.iArtist[i] = ' ';   // tab/newline split the file lines
    for (TInt i = 0; i < l.iTitle.Length(); i++) if (l.iTitle[i] < 32) l.iTitle[i] = ' ';
    iQueue.Append(l);
    while (iQueue.Count() > KMaxQueue) iQueue.Remove(0);
    Save();
    iWaitUntil = 0;
}

void CScrobbler::Pump()
{
    if (iBusy || iQueue.Count() == 0 || !Enabled() || CYtSession::UnixNow() < iWaitUntil) return;
    TInt n = Min(KBatch, iQueue.Count());
    yt::Str payload = "[";
    for (TInt i = 0; i < n; i++) { if (i) payload += ","; payload += ListenJson(iQueue[i]); }
    payload += "]";
    iBusy = 1; iBatch = n;
    Send(n == 1 ? "single" : "import", payload, ETagBatch);
}

void CScrobbler::NetReply(TInt aTag, TInt aErr, TInt aHttp, const TDesC8& aBody)
{
    TBool tokenBad = aHttp == 401;
    TBool ok = EFalse;
    if (aErr == KErrNone) {
        yt::Json j;
        if (yt::Json::parse((const char*)aBody.Ptr(), (size_t)aBody.Length(), j)) {
            if (j.get("status").str() == "ok") ok = ETrue;
            else if (j.get("code").toInt() == 401) tokenBad = ETrue;
        }
    }
    if (tokenBad) {
        iBadToken = iSet.iLbToken;
        iStatus = _L("ListenBrainz refused the token");
    }
    if (aTag != ETagBatch) return;
    iBusy = 0;
    if (ok) {
        for (TInt i = 0; i < iBatch && iQueue.Count(); i++) iQueue.Remove(0);
        Save();
        iStatus.Format(_L("Sent %d listen(s)"), iBatch);
    } else if (!tokenBad) {
        iStatus.Format(_L("Not sent yet (%d)"), aErr ? aErr : aHttp);
        iWaitUntil = CYtSession::UnixNow() + KRetrySecs;
    }
}

void CScrobbler::Tick(const TQItem* aCur, TBool aPlaying, TInt aPosMs, TInt aDurMs)
{
    if (!aCur || aCur->iId != iVid) {
        iVid.Copy(aCur ? TPtrC(aCur->iId) : TPtrC());
        iPlayedMs = 0; iHaveLast = EFalse; iSent = 0; iStarted = 0;
    }
    if (aCur && aPlaying) {
        if (!iHaveLast) {
            if (!iStarted) { iStarted = CYtSession::UnixNow(); NowPlaying(*aCur); }
        } else {
            TInt d = aPosMs - iLastPos;
            if (d > 0 && d < 5000) iPlayedMs += d;
            else if (aPosMs < 2000 && iLastPos > 10000 && iSent) {      // repeat one: same song again
                iPlayedMs = 0; iSent = 0; iStarted = CYtSession::UnixNow(); NowPlaying(*aCur);
            }
        }
        iLastPos = aPosMs; iHaveLast = ETrue;
        if (!iSent) {
            TInt total = aDurMs > 0 ? aDurMs : aCur->iDurSecs * 1000;
            TInt need = 240000;
            if (total) need = Min(240000, total / 2);
            if ((total >= 30000 || !total) && iPlayedMs >= need) {
                iSent = 1;
                AddListen(*aCur, iStarted, total);
            }
        }
    }
    Pump();
}
