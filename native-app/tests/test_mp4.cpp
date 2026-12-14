// Host tests for core/mp4: read YouTube-style fragmented MP4 (tests/data/mp4, made with ffmpeg)
// and join H.264 + AAC into one progressive MP4. The output is read back here and every sample
// is compared byte for byte with the source; tests/mp4_check.sh also decodes it with ffmpeg.
#include "check.h"
#include "../core/mp4.h"
#include <stdio.h>
#include <stdlib.h>

using namespace yt;

class FileSource : public Mp4Source {
public:
    explicit FileSource(const char* path) : f_(fopen(path, "rb")), size_(0), limit_(0) {
        if (f_) { fseek(f_, 0, SEEK_END); size_ = (U64)ftell(f_); }
        limit_ = size_;
    }
    ~FileSource() { if (f_) fclose(f_); }
    bool ok() const { return f_ != 0; }
    void Cut(U64 n) { limit_ = n < size_ ? n : size_; }     // pretend the download stopped at n
    U64 Size() { return limit_; }
    bool ReadAt(U64 pos, void* buf, size_t len) {
        if (!f_ || pos + len > limit_) return false;
        fseek(f_, (long)pos, SEEK_SET);
        return fread(buf, 1, len, f_) == len;
    }
private:
    FILE* f_;
    U64 size_, limit_;
};

class MemSource : public Mp4Source {
public:
    explicit MemSource(const Str& s) : s_(s) {}
    U64 Size() { return s_.size(); }
    bool ReadAt(U64 pos, void* buf, size_t len) {
        if (pos + len > s_.size()) return false;
        memcpy(buf, s_.data() + pos, len);
        return true;
    }
private:
    Str s_;
};

class MemSink : public Mp4Sink {
public:
    bool Write(const void* b, size_t n) { s.append((const char*)b, n); return true; }
    Str s;
};

static U32 B32(const Str& s, size_t at) {
    const unsigned char* p = (const unsigned char*)s.data() + at;
    return ((U32)p[0] << 24) | ((U32)p[1] << 16) | ((U32)p[2] << 8) | p[3];
}

// find box `type` inside [from, to) of s; returns payload offset or 0
static size_t Find(const Str& s, size_t from, size_t to, const char* type, U32* size = 0) {
    while (from + 8 <= to) {
        U32 sz = B32(s, from);
        if (sz < 8 || from + sz > to) return 0;
        if (!memcmp(s.data() + from + 4, type, 4)) { if (size) *size = sz - 8; return from + 8; }
        from += sz;
    }
    return 0;
}

// Reads back one trak of our progressive output: sample sizes + file offsets (stsz/stsc/stco).
struct BackTrack { Vec<U32> sizes; Vec<U64> offs; U32 ctts, stss, elst; };
static bool ReadBack(const Str& f, size_t trakAt, U32 trakLen, BackTrack& b) {
    b.ctts = b.stss = b.elst = 0;
    U32 l;
    size_t mdia = Find(f, trakAt, trakAt + trakLen, "mdia", &l);
    size_t edts = Find(f, trakAt, trakAt + trakLen, "edts", 0);
    if (edts) b.elst = 1;
    size_t minf = mdia ? Find(f, mdia + 0, mdia + l, "minf", &l) : 0;
    size_t stbl = minf ? Find(f, minf, minf + l, "stbl", &l) : 0;
    if (!stbl) return false;
    size_t end = stbl + l;
    U32 n;
    size_t stsz = Find(f, stbl, end, "stsz", &n), stsc = Find(f, stbl, end, "stsc", &n);
    size_t stco = Find(f, stbl, end, "stco", &n);
    if (Find(f, stbl, end, "ctts", &n)) b.ctts = 1;
    if (Find(f, stbl, end, "stss", &n)) b.stss = 1;
    if (!stsz || !stsc || !stco) return false;
    U32 count = B32(f, stsz + 8);
    for (U32 i = 0; i < count; i++) b.sizes.push_back(B32(f, stsz + 12 + 4 * i));
    U32 nchunks = B32(f, stco + 4), nruns = B32(f, stsc + 4);
    size_t si = 0;
    for (U32 c = 0; c < nchunks; c++) {
        U32 per = 0;
        for (U32 r = 0; r < nruns; r++)
            if (B32(f, stsc + 8 + 12 * r) <= c + 1) per = B32(f, stsc + 8 + 12 * r + 4);
        U64 off = B32(f, stco + 8 + 4 * c);
        for (U32 k = 0; k < per && si < b.sizes.size(); k++, si++) { b.offs.push_back(off); off += b.sizes[si]; }
    }
    return b.offs.size() == b.sizes.size();
}

// every sample of `t` (read from src) is in the output at the offset the output's tables give
static bool SamplesMatch(Mp4Source& src, const Mp4Track& t, const Str& out, const BackTrack& b) {
    if (b.sizes.size() != t.samples.size()) return false;
    Str buf;
    for (size_t i = 0; i < t.samples.size(); i++) {
        const Mp4Sample& s = t.samples[i];
        if (b.sizes[i] != s.size || b.offs[i] + s.size > out.size()) return false;
        buf = Str((size_t)s.size, '\0');
        if (!src.ReadAt(s.pos, &buf[0], s.size)) return false;
        if (memcmp(buf.data(), out.data() + b.offs[i], s.size)) return false;
    }
    return true;
}

static void TestRead() {
    FileSource v("data/mp4/v_main.mp4"), a("data/mp4/a_aac.mp4");
    CHECK(v.ok() && a.ok());
    Mp4Track tv, ta;
    Str err;
    CHECK(Mp4ReadFragmented(v, tv, err));
    CHECK(tv.video);
    CHECK(tv.timescale == 15360);
    CHECK(tv.samples.size() == 120);
    CHECK(tv.width == (320u << 16) && tv.height == (180u << 16));
    CHECK(tv.Duration() == 4u * 15360u);
    CHECK(Str(tv.stsd.data() + 4, 4) == "stsd");
    CHECK(tv.stsd.find("avcC") != Str::npos);
    int sync = 0, cts = 0;
    for (size_t i = 0; i < tv.samples.size(); i++) { sync += tv.samples[i].sync; cts += tv.samples[i].cts != 0; }
    CHECK(sync == 2);                       // keyframes at 0 s and 2 s
    CHECK(tv.samples[0].sync && tv.samples[60].sync);
    CHECK(cts > 0);                         // B-frames
    CHECK(Mp4ReadFragmented(a, ta, err));
    CHECK(!ta.video);
    CHECK(ta.timescale == 44100);
    CHECK(ta.samples.size() == 174);
    CHECK(ta.stsd.find("esds") != Str::npos);

    // a download in progress: only complete fragments' samples
    FileSource cut("data/mp4/v_main.mp4");
    cut.Cut(cut.Size() / 2);
    Mp4Track tc;
    CHECK(Mp4ReadFragmented(cut, tc, err));
    CHECK(tc.samples.size() > 0 && tc.samples.size() < 120);
    CHECK(tc.samples.back().pos + tc.samples.back().size <= cut.Size());

    // not MP4 / not fragmented
    MemSource junk("this is not an mp4 file at all.");
    Mp4Track tj;
    CHECK(!Mp4ReadFragmented(junk, tj, err));
    CHECK(!err.empty());
}

static void TestMux(const char* vpath, size_t vcount) {
    FileSource v(vpath), a("data/mp4/a_aac.mp4");
    Mp4Track tv, ta;
    Str err;
    CHECK(Mp4ReadFragmented(v, tv, err) && Mp4ReadFragmented(a, ta, err));
    CHECK(tv.samples.size() == vcount);
    MemSink out;
    Mp4Muxer m;
    CHECK(m.Start(v, tv, a, ta, out, err));
    int r, steps = 0;
    while ((r = m.Step(16 * 1024, err)) > 0) steps++;
    CHECK(r == 0);
    CHECK(steps > 3);                                  // really worked in steps
    CHECK(m.Done() == m.Total());
    CHECK(m.Total() == tv.Bytes() + ta.Bytes());
    const Str& f = out.s;
    CHECK(f.size() == m.OutputSize());
    // ftyp, moov, mdat in that order (moov first: the phone can start playing at once)
    CHECK(Str(f.data() + 4, 4) == "ftyp");
    U32 ftyp = B32(f, 0);
    CHECK(Str(f.data() + ftyp + 4, 4) == "moov");
    U32 moov = B32(f, ftyp);
    CHECK(Str(f.data() + ftyp + moov + 4, 4) == "mdat");
    CHECK(B32(f, ftyp + moov) == f.size() - ftyp - moov);
    // two traks; every sample where the tables say
    size_t p = ftyp + 8, end = ftyp + moov;
    BackTrack b[2];
    int n = 0;
    while (p + 8 <= end && n < 2) {
        U32 sz = B32(f, p);
        if (!memcmp(f.data() + p + 4, "trak", 4)) { CHECK(ReadBack(f, p + 8, sz - 8, b[n])); n++; }
        p += sz;
    }
    CHECK(n == 2);
    if (n == 2) {
        CHECK(SamplesMatch(v, tv, f, b[0]));
        CHECK(SamplesMatch(a, ta, f, b[1]));
        CHECK(b[0].ctts && b[0].stss);                 // B-frames, keyframe table
        CHECK(!b[1].ctts && !b[1].stss);               // audio: neither
    }
}

static void TestNegativeCts() {
    FileSource v("data/mp4/v_negcts.mp4");
    Mp4Track tv;
    Str err;
    CHECK(Mp4ReadFragmented(v, tv, err));
    int neg = 0;
    for (size_t i = 0; i < tv.samples.size(); i++) neg += tv.samples[i].cts < 0;
    CHECK(neg > 0);                                    // the input really has negative offsets
    TestMux("data/mp4/v_negcts.mp4", 75);              // shifted to version-0 ctts plus an edit
}

static void TestOneTrack() {
    FileSource a("data/mp4/a_aac.mp4"), none("data/mp4/a_aac.mp4");
    Mp4Track ta, tv;
    Str err;
    CHECK(Mp4ReadFragmented(a, ta, err));
    MemSink out;
    Mp4Muxer m;
    CHECK(m.Start(none, tv, a, ta, out, err));         // audio only (background downloads)
    int r;
    while ((r = m.Step(1 << 20, err)) > 0) {}
    CHECK(r == 0 && out.s.size() == m.OutputSize());
    Mp4Muxer m2;
    Mp4Track e1, e2;
    CHECK(!m2.Start(none, e1, none, e2, out, err));
}

int main() {
    TestRead();
    TestMux("data/mp4/v_main.mp4", 120);
    TestNegativeCts();
    TestOneTrack();
    // write one joined file for tests/mp4_check.sh (ffmpeg decode comparison)
    {
        FileSource v("data/mp4/v_main.mp4"), a("data/mp4/a_aac.mp4");
        FILE* f = fopen(getenv("MP4_OUT") ? getenv("MP4_OUT") : "/tmp/retrotube_mux_test.mp4", "wb");
        class FSink : public Mp4Sink {
        public:
            explicit FSink(FILE* f) : f_(f) {}
            bool Write(const void* b, size_t n) { return fwrite(b, 1, n, f_) == n; }
            FILE* f_;
        } sink(f);
        Str err;
        CHECK(f && Mp4Mux(v, a, sink, err));
        if (f) fclose(f);
    }
    TEST_DONE("mp4");
}
