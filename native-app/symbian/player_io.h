// player_io.h: the thin interfaces the player needs from the network/parser
// side. The player never includes net.h or core/*; the integrator writes small
// adapters (CNet + yt::ParsePlayer + yt::ParseM3u8 + FilterSegment) that
// implement these. All callbacks must arrive on the UI thread (active scheduler).
#ifndef YT_PLAYER_IO_H
#define YT_PLAYER_IO_H
#include <e32base.h>

const TInt KNoLoudness = KMinTInt;

// What IStreamSource found for a song (valid only during the callback; the
// player copies what it needs).
class CStreamInfo : public CBase
{
public:
    ~CStreamInfo() { iSegUrls.ResetAndDestroy(); }
    RPointerArray<HBufC8> iSegUrls;  // HLS audio segment URLs in order
    TInt iDurMs;                     // song length from the player answer, 0 = unknown
    TInt iTotalMs;                   // sum of the playlist segment durations, 0 = unknown
    TInt iLoudnessCb;                // loudness in 1/100 dB or KNoLoudness
    CStreamInfo() : iDurMs(0), iTotalMs(0), iLoudnessCb(KNoLoudness) {}
};

class MResolveObserver
{
public:
    // aErr != KErrNone: no client could give a playable stream (aInfo may be NULL).
    virtual void ResolveDone(TInt aTag, TInt aErr, const CStreamInfo* aInfo) = 0;
};

// song id -> HLS segment URLs (session, client chain, master + media m3u8 parsing).
class IStreamSource
{
public:
    // Async. aAttempt 0 = first try. The player calls it again with aAttempt+1
    // when the first segment of the previous answer was refused (so the source
    // moves on to its next player client); return error through ResolveDone
    // when it has no more clients.
    virtual TInt Resolve(const TDesC8& aVideoId, TInt aTag, TInt aAttempt, MResolveObserver& aObs) = 0;
    virtual void CancelResolve(TInt aTag) = 0;
};

class MSegmentObserver
{
public:
    // aAdts: the segment with ID3 stripped (core FilterSegment), ADTS frames only.
    // Valid only during the call.
    virtual void SegmentDone(TInt aTag, TInt aErr, const TDesC8& aAdts) = 0;
};

class ISegmentFetcher
{
public:
    // Async GET of one segment. aPrio: 0 = playing song, 1 = prefetch/offline.
    // Exactly one SegmentDone per accepted request (none after Cancel(aTag)).
    virtual TInt FetchSegment(const TDesC8& aUrl, TInt aTag, TInt aPrio, MSegmentObserver& aObs) = 0;
    virtual void Cancel(TInt aTag) = 0;
};

// Optional: naming + ID3 tag for songs exported to the download folder.
class IExportTagger
{
public:
    // File name (no folder) like "Artist - Title.aac".
    virtual void FileName(const TDesC& aTitle, const TDesC& aArtist, const TDesC& aAlbum, TDes& aOut) = 0;
    // ID3v2.3 header bytes to put in front of the ADTS data (may be NULL/empty). Caller owns result.
    virtual HBufC8* Id3HeaderL(const TDesC& aTitle, const TDesC& aArtist, const TDesC& aAlbum) = 0;
};
#endif
