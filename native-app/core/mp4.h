// RetroTube core: MP4 remuxer. YouTube sends H.264 video and AAC audio as two separate
// fragmented MP4 files (DASH: ftyp, moov with mvex, sidx, then moof+mdat pairs). The 808's
// player wants one ordinary MP4 with both tracks, so this joins them into a progressive MP4
// (ftyp, moov first, then one mdat with the samples interleaved about once a second).
//
// Portable C++98, no exceptions, no STL on Symbian (yt::Vec), all I/O through the two small
// interfaces below so the Symbian side can use RFile. The writer works in steps
// (Mp4Muxer::Step) so the app can run it from an active object and show progress.
//
// Memory: about 20 bytes per sample (a 10-minute 360p video plus audio is about 1 MB).
#ifndef YT_MP4_H
#define YT_MP4_H
#include "ytstr.h"

namespace yt {

typedef unsigned long long U64;
typedef unsigned int U32;

class Mp4Source {                     // random-access input (an RFile on the phone)
public:
    virtual ~Mp4Source() {}
    virtual U64 Size() = 0;
    virtual bool ReadAt(U64 pos, void* buf, size_t len) = 0;   // false: short read / error
};

class Mp4Sink {                       // sequential output
public:
    virtual ~Mp4Sink() {}
    virtual bool Write(const void* buf, size_t len) = 0;
};

struct Mp4Sample {
    U64 pos;          // byte offset in the source file
    U32 size;
    U32 duration;     // in the track's timescale
    int cts;          // composition offset (may be negative in the source)
    bool sync;
    U64 dts;          // decode time in the track's timescale (from tfdt when the file has it)
    Mp4Sample() : pos(0), size(0), duration(0), cts(0), sync(true), dts(0) {}
};

struct Mp4Track {
    U32 trackId, timescale;
    bool video;                 // 'vide' handler, else 'soun'
    U32 width, height;          // tkhd 16.16 values as read (video)
    Str stsd;                   // the whole stsd box, copied unchanged
    Str lang;                   // mdhd language (2 bytes) as read
    bool hasEdit;
    long long editMediaTime;    // elst media_time of the source (-1 = empty edit)
    Vec<Mp4Sample> samples;
    Mp4Track() : trackId(0), timescale(0), video(false), width(0), height(0),
                 hasEdit(false), editMediaTime(0) {}
    U64 Duration() const;       // sum of sample durations
    U64 Bytes() const;          // sum of sample sizes
};

// Reads a fragmented MP4 with one track (as YouTube's adaptive streams are). Also takes a file
// that ends early (a download in progress): it keeps the fragments that are complete.
// false with err set when the file is not a usable fragmented MP4.
// dataShift: the file holds the source's head, then the source from a later offset on (a
// stream restarted after a seek); an absolute base_data_offset in a tfhd is moved back by it.
bool Mp4ReadFragmented(Mp4Source& src, Mp4Track& out, Str& err, U64 dataShift = 0);

// ------------------------------------------------------------------ streaming helpers
// The segment index (sidx) after the moov: where each fragment starts and its time.
struct Mp4IndexRef {
    U64 offset;       // file offset of the fragment's moof
    U32 size;         // bytes of the fragment (moof + mdat)
    U64 time;         // earliest presentation time, in timescale
    U32 duration;
    Mp4IndexRef() : offset(0), size(0), time(0), duration(0) {}
};
struct Mp4Index {
    U32 timescale;
    U64 headEnd;      // bytes before the first fragment (ftyp, moov, sidx): the stream's head
    Vec<Mp4IndexRef> refs;
    Mp4Index() : timescale(0), headEnd(0) {}
    size_t Find(U64 ms) const;      // the fragment that holds ms (the last one starting at or before it)
    U64 TotalMs() const;
};
// Needs the head of the file (a first download piece is enough). false: no sidx.
bool Mp4ReadIndex(Mp4Source& src, Mp4Index& out, Str& err);

// Presentation time of sample i in ms (its edit applied, never below 0).
U64 Mp4SampleMs(const Mp4Track& t, size_t i);
// Time in ms where the samples read so far end.
U64 Mp4EndMs(const Mp4Track& t);
// The last sync sample at or before ms (0 when there is none).
size_t Mp4SyncAtOrBefore(const Mp4Track& v, U64 ms);
// A copy of t with samples [first, first + count). A slice that does not start at sample 0
// gets an edit that starts its presentation at its first sample (a video slice starts at a
// sync sample); its sample positions still point into t's file.
void Mp4Slice(const Mp4Track& t, size_t first, size_t count, Mp4Track& out);

// One playable piece of a stream: video [v0, v0+vn) and audio [a0, a0+an), as its own MP4.
struct Mp4Window {
    size_t v0, vn, a0, an;
    U64 startMs, endMs;     // presentation time of the stream it covers
    bool last;              // reaches the end of both tracks
    Mp4Window() : v0(0), vn(0), a0(0), an(0), startMs(0), endMs(0), last(false) {}
};
// Plans the window that starts at video sample vFrom (a sync sample) with what has been read
// so far: it ends at the last keyframe before which both tracks are complete. allDone: both
// tracks are read to the end, so the window takes everything left. false when it would hold
// less than minMs (and it is not the end).
bool Mp4PlanWindow(const Mp4Track& v, const Mp4Track& a, size_t vFrom, bool allDone, U64 minMs,
                   Mp4Window& w);

class Mp4Muxer {
public:
    Mp4Muxer();
    // video and audio as read by Mp4ReadFragmented; either may have no samples (one-track file).
    // Writes ftyp + moov at once; false with err on a bad input.
    bool Start(Mp4Source& vsrc, const Mp4Track& v, Mp4Source& asrc, const Mp4Track& a,
               Mp4Sink& out, Str& err);
    // Copies up to maxBytes of samples. Returns 1 while there is more, 0 when done, -1 on error.
    int Step(size_t maxBytes, Str& err);
    U64 Done() const { return done_; }       // sample bytes copied
    U64 Total() const { return total_; }     // sample bytes in all
    U64 OutputSize() const { return outSize_; }
private:
    struct Chunk { int track; size_t first, count; };
    Mp4Source* src_[2];
    const Mp4Track* trk_[2];
    Mp4Sink* out_;
    Vec<Chunk> chunks_;
    size_t ci_, si_;            // current chunk, sample within it
    U64 done_, total_, outSize_;
    Str buf_;
};

// one call: Start + Step until done (host tools and tests)
bool Mp4Mux(Mp4Source& vsrc, Mp4Source& asrc, Mp4Sink& out, Str& err);

} // namespace yt
#endif
