// Host test for core/hls.cpp. Mirrors pys60/tests/test_offline.py TestHls (MEDIA
// playlist, id3_segment, strip_id3/count_frames). The Python used a real AAC file;
// here the ADTS frames are synthesized.
// Build: g++ -std=gnu++98 -Wall -Wextra -I core tests/test_hls.cpp core/hls.cpp
#include <cstdio>

#include "../core/hls.h"

static int g_run = 0;
static int g_fail = 0;

#define CHECK_STR(got, want)                                                              \
    do {                                                                                  \
        ++g_run;                                                                          \
        yt::Str g_ = (got);                                                           \
        yt::Str w_ = (want);                                                          \
        if (g_ != w_) {                                                                   \
            ++g_fail;                                                                     \
            std::fprintf(stderr, "FAIL %s:%d %s\n  got  [%s]\n  want [%s]\n", __FILE__,   \
                         __LINE__, #got, g_.c_str(), w_.c_str());                         \
        }                                                                                 \
    } while (0)

#define CHECK(c)                                                                          \
    do {                                                                                  \
        ++g_run;                                                                          \
        if (!(c)) {                                                                       \
            ++g_fail;                                                                     \
            std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c);              \
        }                                                                                 \
    } while (0)

#define CHECK_NUM(got, want)                                                              \
    do {                                                                                  \
        ++g_run;                                                                          \
        double g_ = (got);                                                                \
        double w_ = (want);                                                               \
        if (g_ != w_) {                                                                   \
            ++g_fail;                                                                     \
            std::fprintf(stderr, "FAIL %s:%d %s = %g, want %g\n", __FILE__, __LINE__,     \
                         #got, g_, w_);                                                   \
        }                                                                                 \
    } while (0)

static yt::Str B(unsigned int v) { return yt::Str(1, static_cast<char>(v)); }

// pys60 test_offline.MASTER / MEDIA
static const char kMedia[] =
    "#EXTM3U\n"
    "#EXT-X-TARGETDURATION:7\n"
    "#EXTINF:7.0,\n"
    "https://rr1---sn-a.googlevideo.com/s/0/file/seg.ts\n"
    "#EXTINF:3.5,\n"
    "seg1.ts\n"
    "#EXT-X-ENDLIST\n";

// n ADTS frames, AAC-LC, 44.1 kHz (sfi 4), stereo; each frame payload is 50 bytes.
static yt::Str MakeAdts(size_t frames) {
    yt::Str out;
    for (size_t i = 0; i < frames; i++) {
        unsigned char h[7];
        yt::AdtsHeader(2, 4, 2, 50, h);
        out.append(reinterpret_cast<const char*>(h), 7);
        out += yt::Str(50, static_cast<char>(0x21 + (i & 7)));
    }
    return out;
}

// pys60 test_offline.id3_segment: ID3v2.3 with one 20-byte PRIV frame, then payload.
static yt::Str Id3Segment(const yt::Str& payload) {
    yt::Str body = "PRIV" + yt::Str("\x00\x00\x00\x0a\x00\x00", 6) + yt::Str(10, '\0');
    size_t n = body.size();
    yt::Str size = B((n >> 21) & 0x7f) + B((n >> 14) & 0x7f) + B((n >> 7) & 0x7f) + B(n & 0x7f);
    return yt::Str("ID3\x03\x00\x00", 6) + size + body + payload;
}

static const unsigned char* U8(const yt::Str& s) {
    return reinterpret_cast<const unsigned char*>(s.data());
}

int main() {
    using namespace yt;

    // ---- m3u8: segments, durations, start times, relative URI resolution, ENDLIST
    Playlist pl;
    bool any = ParseM3u8(kMedia, "https://m/pl/index.m3u8", pl);
    CHECK(any);
    CHECK(pl.segments.size() == 2);
    CHECK_NUM(pl.total, 10.5);
    CHECK(pl.ended);
    CHECK_STR(pl.mapUri, "");
    CHECK_NUM(pl.segments[0].start, 0.0);
    CHECK_NUM(pl.segments[0].duration, 7.0);
    CHECK_STR(pl.segments[0].uri, "https://rr1---sn-a.googlevideo.com/s/0/file/seg.ts");
    CHECK_NUM(pl.segments[1].start, 7.0);
    CHECK_NUM(pl.segments[1].duration, 3.5);
    CHECK_STR(pl.segments[1].uri, "https://m/pl/seg1.ts");  // python: (7.0, 'https://m/pl/seg1.ts')

    // ---- the ARCH signature: segments only, no resolution
    yt::Vec<Segment> segs;
    CHECK(ParseM3u8(kMedia, segs));
    CHECK(segs.size() == 2);
    CHECK_STR(segs[1].uri, "seg1.ts");
    CHECK_NUM(segs[1].start, 7.0);

    // ---- no segments: false, empty
    CHECK(!ParseM3u8("#EXTM3U\n#EXT-X-ENDLIST\n", segs));
    CHECK(segs.empty());

    // ---- EXT-X-MAP init section, CRLF line endings, missing/bad EXTINF duration
    yt::Str crlf =
        "#EXTM3U\r\n#EXT-X-MAP:URI=\"init.mp4\",BYTERANGE=\"720@0\"\r\n"
        "#EXTINF:4.25,title\r\na.m4s\r\n#EXTINF:abc,\r\nb.m4s\r\n#EXTINF:2\r\nc.m4s\r\n";
    CHECK(ParseM3u8(crlf, "https://h/x/y.m3u8", pl));
    CHECK_STR(pl.mapUri, "https://h/x/init.mp4");
    CHECK(!pl.ended);
    CHECK(pl.segments.size() == 3);
    CHECK_NUM(pl.segments[0].duration, 4.25);
    CHECK_STR(pl.segments[0].uri, "https://h/x/a.m4s");
    CHECK_NUM(pl.segments[1].duration, 0.0);
    CHECK_NUM(pl.segments[2].duration, 2.0);
    CHECK_NUM(pl.segments[2].start, 4.25);
    CHECK_NUM(pl.total, 6.25);

    // ---- no base: URIs stay as they are
    CHECK(ParseM3u8("#EXTINF:1,\nrel.ts\n", segs));
    CHECK_STR(segs[0].uri, "rel.ts");

    // ---- ID3 segment: strip_id3 and FilterSegment give back the ADTS bytes
    yt::Str adts = MakeAdts(20);
    yt::Str seg = Id3Segment(adts);
    CHECK(StripId3(U8(seg), seg.size()) == 10 + 20);
    unsigned char* out = new unsigned char[seg.size()];
    size_t w = FilterSegment(U8(seg), seg.size(), out);
    CHECK(w == adts.size());
    CHECK(yt::Str(reinterpret_cast<const char*>(out), w) == adts);
    delete[] out;

    // ---- count_frames: frames and sample rate (python: rate 44100, frames > 10)
    size_t frames = 0;
    unsigned int rate = 0;
    CHECK(CountAdtsFrames(U8(adts), adts.size(), frames, rate));
    CHECK(frames == 20);
    CHECK(rate == 44100);
    CHECK(!CountAdtsFrames(U8(yt::Str("ID3xxxxxxxxx")), 12, frames, rate));  // raises in python
    CHECK(CountAdtsFrames(U8(yt::Str()), 0, frames, rate));
    CHECK(frames == 0 && rate == 0);

    // ---- stacked ID3 tags, and a tag with the footer flag (adds 10 bytes)
    yt::Str stacked = Id3Segment("") + Id3Segment("") + adts;
    CHECK(StripId3(U8(stacked), stacked.size()) == stacked.size() - adts.size());
    yt::Str footer = yt::Str("ID3\x04\x00\x10", 6) + yt::Str(4, '\0') + yt::Str(10, 'F');
    yt::Str footed = footer + adts;  // size 0 + footer flag: 10 header + 10 footer bytes
    CHECK(StripId3(U8(footed), footed.size()) == 20);
    CHECK(footed.substr(StripId3(U8(footed), footed.size())) == adts);

    // ---- a short or truncated tag never reads past the end
    yt::Str trunc = Id3Segment(adts).substr(0, 15);
    CHECK(StripId3(U8(trunc), trunc.size()) == trunc.size());
    CHECK(StripId3(U8(yt::Str("ID")), 2) == 0);

    // ---- a frame with a bad syncword / bad sample rate index is rejected
    yt::Str junk = adts;
    junk[57] = 0x00;  // first byte of the second frame (frames are 57 bytes) is not 0xFF
    CHECK(!CountAdtsFrames(U8(junk), junk.size(), frames, rate));
    yt::Str badrate = adts;
    badrate[2] = static_cast<char>(0x3C);  // sfi 15
    CHECK(!CountAdtsFrames(U8(badrate), badrate.size(), frames, rate));

    // ---- AdtsHeader: 7 bytes, frame length = payload + 7, one AAC frame each
    unsigned char h[7];
    AdtsHeader(2, 4, 2, 50, h);
    CHECK(h[0] == 0xFF && h[1] == 0xF1 && h[6] == 0xFC);
    CHECK(h[2] == ((1 << 6) | (4 << 2) | 0));       // profile LC, sfi 4, channel bit 2 = 0
    CHECK(h[3] == ((2 << 6) | ((57 >> 11) & 3)));   // channels 2, frame length high bits
    CHECK(h[4] == ((57 >> 3) & 0xFF));
    CHECK(h[5] == (((57 & 7) << 5) | 0x1F));
    yt::Str one(reinterpret_cast<const char*>(h), 7);
    one += yt::Str(50, 'x');
    CHECK(CountAdtsFrames(U8(one), one.size(), frames, rate) && frames == 1);

    // ---- large frame length spans the high bits (flen 0x1234 = 4660)
    unsigned char big[7];
    AdtsHeader(2, 3, 1, 4660 - 7, big);
    CHECK(big[3] == ((1 << 6) | ((4660 >> 11) & 3)));
    CHECK(big[4] == ((4660 >> 3) & 0xFF));

    std::printf("test_hls: %d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
