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


// streaming: index, windows that cut at keyframes, a restarted stream after a seek
static Str ReadAll(const char* path) {
    FILE* f = fopen(path, "rb");
    Str s;
    if (!f) return s;
    char b[4096];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) s.append(b, n);
    fclose(f);
    return s;
}

static void TestStream() {
    FileSource v("data/mp4/v_main.mp4"), a("data/mp4/a_aac.mp4");
    Mp4Track tv, ta;
    Str err;
    CHECK(Mp4ReadFragmented(v, tv, err) && Mp4ReadFragmented(a, ta, err));
    // decode times run on without gaps
    bool cont = true;
    for (size_t i = 1; i < tv.samples.size(); i++)
        if (tv.samples[i].dts != tv.samples[i - 1].dts + tv.samples[i - 1].duration) cont = false;
    CHECK(cont);
    CHECK(Mp4EndMs(tv) == 4000);
    CHECK(Mp4SampleMs(tv, 60) == 2066);               // no edit list: the first frame shows at 66 ms
    CHECK(Mp4SyncAtOrBefore(tv, 3500) == 60);
    CHECK(Mp4SyncAtOrBefore(tv, 1999) == 0);
    // the index
    Mp4Index ix;
    CHECK(Mp4ReadIndex(v, ix, err));
    CHECK(ix.refs.size() >= 2);
    CHECK(ix.TotalMs() >= 3900 && ix.TotalMs() <= 4100);
    Str vf = ReadAll("data/mp4/v_main.mp4");
    CHECK(ix.headEnd < vf.size() && Str(vf.data() + ix.headEnd + 4, 4) == "moof");
    for (size_t i = 0; i < ix.refs.size(); i++)
        CHECK(Str(vf.data() + ix.refs[i].offset + 4, 4) == "moof");
    size_t k = ix.Find(3000);
    CHECK(k > 0 && ix.refs[k].time * 1000 / ix.timescale <= 3000);
    CHECK(ix.Find(0) == 0);
    Mp4Index none;
    FileSource n("data/mp4/v_negcts.mp4");
    CHECK(!Mp4ReadIndex(n, none, err));
    // windows: the first ends at the 2 s keyframe, the last takes the rest
    Mp4Window w;
    CHECK(Mp4PlanWindow(tv, ta, 0, false, 500, w));
    CHECK(w.v0 == 0 && w.vn == 60 && w.startMs == 0 && w.endMs == 2066 && !w.last);
    CHECK(w.a0 == 0 && w.an > 80 && w.an < 95);
    Mp4Window wx;
    CHECK(!Mp4PlanWindow(tv, ta, 0, false, 2500, wx));          // too short yet
    Mp4Window w2;
    CHECK(Mp4PlanWindow(tv, ta, 60, true, 500, w2));
    CHECK(w2.v0 == 60 && w2.vn == 60 && w2.last && w2.startMs == 2066);
    CHECK(w.a0 + w.an == w2.a0 && w2.a0 + w2.an == ta.samples.size());   // audio split, nothing lost
    // a download cut in the middle: no window until the audio and the next keyframe are there
    FileSource vc("data/mp4/v_main.mp4");
    vc.Cut(vf.size() / 3);
    Mp4Track tvc;
    CHECK(Mp4ReadFragmented(vc, tvc, err));
    CHECK(!Mp4PlanWindow(tvc, ta, 0, false, 500, wx));
    // slices: a later video slice starts its presentation at its keyframe
    Mp4Track sv;
    Mp4Slice(tv, 60, 60, sv);
    CHECK(sv.samples.size() == 60 && sv.samples[0].sync && sv.samples[0].dts == 0);
    CHECK(sv.hasEdit && sv.editMediaTime == tv.samples[60].cts);
    CHECK(Mp4SampleMs(sv, 0) == 0);
    Mp4Track sa;
    Mp4Slice(ta, w2.a0, w2.an, sa);
    CHECK(!sa.hasEdit && sa.samples.size() == w2.an);
    // each window muxes into a file whose samples are the source's
    Mp4Muxer m;
    MemSink out;
    CHECK(m.Start(v, sv, a, sa, out, err));
    int r;
    while ((r = m.Step(1 << 20, err)) > 0) {}
    CHECK(r == 0 && out.s.size() == m.OutputSize());
    // a stream restarted from the second fragment: the head, then the source from there on
    Str head = vf.substr(0, (size_t)ix.headEnd);
    Str rest = vf.substr((size_t)ix.refs[1].offset);
    MemSource rs(head + rest);
    Mp4Track tr;
    CHECK(Mp4ReadFragmented(rs, tr, err, ix.refs[1].offset - ix.headEnd));
    CHECK(tr.samples.size() > 0 && tr.samples.size() < tv.samples.size());
    size_t off = tv.samples.size() - tr.samples.size();
    bool same = true;
    for (size_t i = 0; i < tr.samples.size(); i++) {
        const Mp4Sample& x = tr.samples[i];
        const Mp4Sample& y = tv.samples[off + i];
        if (x.dts != y.dts || x.size != y.size || x.cts != y.cts || x.sync != y.sync) same = false;
        else if (memcmp((head + rest).data() + x.pos, vf.data() + y.pos, x.size)) same = false;
    }
    CHECK(same);
    CHECK(Mp4SampleMs(tr, 0) >= 1000);                 // times stay those of the whole video
    // its first window starts where the restart is, not at 0
    Mp4Window wr;
    CHECK(Mp4PlanWindow(tr, ta, 0, true, 500, wr));
    CHECK(wr.startMs == Mp4SampleMs(tr, 0) && wr.a0 > 0);
    Mp4Track sr;
    Mp4Slice(tr, 0, wr.vn, sr);
    CHECK(sr.hasEdit && Mp4SampleMs(sr, 0) == 0);
}

// the phone's loop: pieces arrive by turns (the track that is behind first), a window is cut
// whenever one is ready; together the windows hold every sample once, in order
static void TestGrowingStream() {
    FileSource v("data/mp4/v_main.mp4"), a("data/mp4/a_aac.mp4");
    U64 vlen = v.Size(), alen = a.Size(), vhave = 0, ahave = 0;
    Mp4Track tv, ta;
    Str err;
    size_t from = 0, nextA = 0, windows = 0;
    bool ok = true, last = false;
    for (int guard = 0; guard < 1000 && !last; guard++) {
        bool vdone = vhave >= vlen, adone = ahave >= alen;
        if (!vdone || !adone) {
            bool takeA = vdone || (!adone && !ta.samples.empty() && Mp4EndMs(ta) < Mp4EndMs(tv)) ||
                         (!adone && ta.samples.empty() && !tv.samples.empty());
            if (takeA) { ahave += 3000; if (ahave > alen) ahave = alen; a.Cut(ahave); }
            else { vhave += 3000; if (vhave > vlen) vhave = vlen; v.Cut(vhave); }
            Mp4Track nv, na;
            if (Mp4ReadFragmented(v, nv, err)) tv = nv;
            if (Mp4ReadFragmented(a, na, err)) ta = na;
        }
        bool all = vhave >= vlen && ahave >= alen;
        Mp4Window w;
        if (tv.samples.empty() || ta.samples.empty()) continue;
        if (!Mp4PlanWindow(tv, ta, from, all, 500, w)) continue;
        if (w.v0 != from || w.a0 != nextA || !tv.samples[w.v0].sync) ok = false;
        from = w.v0 + w.vn;
        nextA = w.a0 + w.an;
        windows++;
        last = w.last;
    }
    CHECK(last && ok);
    CHECK(windows >= 2);
    CHECK(from == tv.samples.size() && nextA == ta.samples.size());
}

int main() {
    TestRead();
    TestMux("data/mp4/v_main.mp4", 120);
    TestNegativeCts();
    TestOneTrack();
    TestStream();
    TestGrowingStream();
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
