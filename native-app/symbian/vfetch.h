// vfetch: gets one YouTube video onto the card as an ordinary MP4 the 808 can play.
//   1. session (visitorData) -> /player over the client chain until PickStreams finds
//      H.264 (<= the chosen height) + AAC (core/ytv).
//   2. downloads both streams in 1 MB pieces (&range=a-b in the googlevideo URL, appended to
//      <dir>tmp\<id>.v / .a); a failed piece is retried twice, a refused first piece moves to
//      the next client.
//   3. joins them with core/mp4 (Mp4Muxer::Step from a CIdle, 256 KB a step) into
//      <dir><id>_<height>p.mp4, then deletes the two pieces files.
// Downloads keep the file in F:\YT\ (E:\YT\ when there is no F: drive).
// Watching STREAMS (0.2.0): both streams download side by side, and every few seconds of
// what has arrived is joined into a small MP4 "window" that starts at a keyframe
// (core Mp4PlanWindow / Mp4Slice). The first window plays after about 6 s have arrived;
// the next one is joined while the current one plays and opened when it ends. A seek
// inside what has arrived makes a window from there; a seek further on restarts both
// downloads at that point (the sidx index says where), in a new pair of files that start
// with the stream's head. Windows rotate over three names in tmp\.
// Never touches the network or the disk from a draw callback: everything runs from net
// callbacks and the CIdle.
#ifndef RT_VFETCH_H
#define RT_VFETCH_H
#include <e32base.h>
#include <f32file.h>
#include "adapters.h"
#include "ytv.h"
#include "mp4.h"

enum TFetchStage { EFetchResolve = 0, EFetchDownload, EFetchJoin, EFetchDone };

class MVideoFetchObserver
{
public:
    // aPermille 0..1000 over the whole job
    virtual void FetchProgress(TInt aStage, TInt aPermille) = 0;
    // aErr KErrNone: aPath is the playable MP4. Else aMsg says what failed.
    virtual void FetchDone(TInt aErr, const TDesC& aPath, const TDesC& aMsg) = 0;
    // streaming: a window is ready. aStartMs: where it starts in the whole video, aOffsetMs:
    // where to start playing inside it, aTotalMs: the whole video (0 unknown).
    virtual void FetchWindow(const TDesC& /*aPath*/, TInt /*aStartMs*/, TInt /*aOffsetMs*/,
                             TInt /*aTotalMs*/, TBool /*aLast*/) {}
};

class CRtFileSource;
class CRtFileSink;

class CVideoFetch : public CBase, public MNetClient, public MSessionWaiter
{
public:
    static CVideoFetch* NewL(CNetHub& aHub, CYtSession& aSession, RFs& aFs, MVideoFetchObserver& aObs);
    ~CVideoFetch();
    // aKeep: a download (kept in the YT folder) rather than a watch (cache folder).
    // Returns KErrNone or an error (KErrInUse while another job runs).
    // A watch (!aKeep) streams from aStartMs: FetchWindow calls, no FetchDone unless it fails.
    TInt Start(const TDesC8& aVideoId, TInt aMaxHeight, TBool aKeep, TInt aStartMs = 0);
    TBool Streaming() const { return iState == EStream; }
    void NextWindow();                  // the player reached the end of the window it had
    void SeekStream(TInt aMs);          // play from aMs (a position in the whole video)
    void SetPlayPos(TInt aMs);          // where the player is, in the whole video
    void Cancel();                      // stops and deletes the pieces (no FetchDone)
    TBool Busy() const { return iState != EIdle; }
    const TDesC8& VideoId() const { return iVid; }
    TInt Height() const { return iHeight; }        // of the stream being fetched (0 = not chosen yet)
    // heights the last /player answer offered (ascending), for the quality picker
    const RArray<TInt>& Qualities() const { return iQualities; }
    // the finished file of a video if it is on the card: a download at any height, else a
    // watched copy in the cache at <= aMaxHeight (highest first)
    TBool FindLocal(const TDesC8& aVideoId, TInt aMaxHeight, TDes& aPath);
    static void YtDir(RFs& aFs, TDes& aDir);       // "F:\YT\" or "E:\YT\"
    enum { KCacheKeep = 6, KChunk = 0x100000, KMuxStep = 0x40000, KFirstChunk = 0x40000,
           KFirstWindowMs = 6000, KWindowMs = 5000, KAheadMs = 300000 };
private:
    enum TState { EIdle = 0, ESession, EPlayer, EVideo, EAudio, EJoin, EStream };
    struct TTrackDl {
        TInt iSrcPos;           // next byte of the source to fetch
        TInt iSrcLen;
        TInt iShift;            // source offset - file offset (a restarted stream)
        TInt iFileLen;          // bytes in the file
        TBool iDone;
    };
    CVideoFetch(CNetHub& aHub, CYtSession& aSession, RFs& aFs, MVideoFetchObserver& aObs);
    void ConstructL();
    virtual void NetReply(TInt aTag, TInt aErr, TInt aHttp, const TDesC8& aBody);
    virtual void SessionReady(TInt aErr);
    void SendPlayer();
    void PlayerReply(TInt aErr, TInt aHttp, const TDesC8& aBody);
    void NextClient(const char* aWhy);
    void SendChunk();
    void ChunkReply(TInt aErr, TInt aHttp);
    void StartJoinL();
    static TInt JoinCb(TAny* aSelf);
    TInt JoinStep();
    void Finish(TInt aErr, const TDesC& aMsg);
    // streaming
    void StartStream();
    void SegPath(TInt aTrack, TDes& aPath);
    void SendStreamPiece();
    void StreamReply(TInt aErr, TInt aHttp);
    void ParseTrack(TInt aTrack);
    void ConsiderWindow();
    void StartWindowL(const yt::Mp4Window& aWin);
    static TInt WinCb(TAny* aSelf);
    TInt WinStep();
    void DeliverWindow();
    void RestartAt(TInt aMs);
    void StopWindowMux();
    void DeleteStreamFiles();
    TInt BufferedMs() const;
    static TInt DoneCb(TAny* aSelf);
    void Progress();
    void CloseJoin();
    void TrimCache();
    void PiecePath(TBool aVideo, TDes& aPath);
    void FinalPath(TInt aHeight, TDes& aPath);
    TInt FileSize(const TDesC& aPath);

    CNetHub& iHub;
    CYtSession& iSess;
    RFs& iFs;
    MVideoFetchObserver& iObs;
    TState iState;
    TBuf8<16> iVid;
    TInt iMaxHeight;
    TBool iKeep;
    TInt iClient;               // index in DefaultClients()
    TInt iTag;                  // net tag of the request in flight (0 none)
    TInt iNextTag;
    yt::VFormat iV, iA;
    yt::Str iUa;
    TInt iHeight;
    TInt iPos;                  // bytes of the current stream on the card
    TInt iLen;                  // its length
    TInt iRetries;
    TBool iFirstPiece;
    RArray<TInt> iQualities;
    TFileName iDir;             // "F:\YT\" or the cache folder under it
    TFileName iOut;
    // join
    CIdle* iIdle;
    CRtFileSource* iVs;
    CRtFileSource* iAs;
    CRtFileSink* iSink;
    yt::Mp4Track* iVt;
    yt::Mp4Track* iAt;
    yt::Mp4Muxer* iMux;
    // finish (async, so FetchDone never runs inside Start)
    CAsyncCallBack* iDoneCb;
    TInt iDoneErr;
    TBuf<120> iDoneMsg;
    TInt iLastPermille;
    // streaming
    TTrackDl iDl[2];            // 0 video, 1 audio
    yt::Mp4Track* iTr[2];       // what has been read of each so far
    yt::Mp4Index* iIx[2];       // their sidx (for seeks past what has arrived)
    TInt iCur;                  // track of the piece in flight
    TInt iSeg;                  // file pair number (a restart makes a new pair)
    TInt iStartAtMs;            // Start's aStartMs, applied once the index is known
    TInt iTotalMs;
    size_t iPlayFrom;           // next window starts at this video sample
    yt::Mp4Window iWin;         // the window being joined
    TInt iWinN;
    TBool iWinShown, iWaiting, iLastSent, iNextReady, iNextLast;
    TFileName iNextPath;
    TInt iNextStartMs, iNextEndMs, iCurEndMs, iPlayPosMs, iSeekMs, iOpenOffsetMs;
};
#endif
