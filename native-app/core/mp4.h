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
    Mp4Sample() : pos(0), size(0), duration(0), cts(0), sync(true) {}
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
bool Mp4ReadFragmented(Mp4Source& src, Mp4Track& out, Str& err);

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
