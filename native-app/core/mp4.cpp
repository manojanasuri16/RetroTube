// RetroTube core: MP4 remuxer (fragmented H.264 + fragmented AAC -> one progressive MP4).
// See mp4.h. Box layouts follow ISO/IEC 14496-12.
#include "mp4.h"
#include <string.h>

namespace yt {

// ------------------------------------------------------------------ byte helpers
static U32 Be32(const unsigned char* p) {
    return ((U32)p[0] << 24) | ((U32)p[1] << 16) | ((U32)p[2] << 8) | p[3];
}
static U64 Be64(const unsigned char* p) { return ((U64)Be32(p) << 32) | Be32(p + 4); }

static void Put8(Str& s, U32 v) { s += (char)(v & 0xFF); }
static void Put16(Str& s, U32 v) { Put8(s, v >> 8); Put8(s, v); }
static void Put32(Str& s, U32 v) { Put8(s, v >> 24); Put8(s, v >> 16); Put8(s, v >> 8); Put8(s, v); }
static void Put64(Str& s, U64 v) { Put32(s, (U32)(v >> 32)); Put32(s, (U32)v); }
static void Zeros(Str& s, size_t n) { for (size_t i = 0; i < n; i++) s += '\0'; }
static void Set32(Str& s, size_t at, U32 v) {
    s[at] = (char)(v >> 24); s[at + 1] = (char)(v >> 16); s[at + 2] = (char)(v >> 8); s[at + 3] = (char)v;
}
// box with 8-byte header around payload
static Str Box(const char* type, const Str& payload) {
    Str b;
    Put32(b, (U32)(payload.size() + 8));
    b.append(type, 4);
    b += payload;
    return b;
}
static Str FullBoxHead(U32 version, U32 flags) {
    Str s;
    Put32(s, (version << 24) | (flags & 0xFFFFFF));
    return s;
}

// A box inside an in-memory buffer.
struct BoxRef {
    const unsigned char* p;   // start of payload
    U64 size;                 // payload size
    char type[5];
};

// Next child box of [p, end); false at the end or on a broken box.
static bool NextBox(const unsigned char*& p, const unsigned char* end, BoxRef& b) {
    if (end - p < 8) return false;
    U64 sz = Be32(p);
    size_t hdr = 8;
    memcpy(b.type, p + 4, 4);
    b.type[4] = 0;
    if (sz == 1) {
        if (end - p < 16) return false;
        sz = Be64(p + 8);
        hdr = 16;
    } else if (sz == 0) sz = (U64)(end - p);
    if (sz < hdr || sz > (U64)(end - p)) return false;
    b.p = p + hdr;
    b.size = sz - hdr;
    p += sz;
    return true;
}
static bool FindChild(const unsigned char* p, U64 len, const char* type, BoxRef& out) {
    const unsigned char* end = p + len;
    BoxRef b;
    while (NextBox(p, end, b))
        if (!memcmp(b.type, type, 4)) { out = b; return true; }
    return false;
}

U64 Mp4Track::Duration() const {
    U64 d = 0;
    for (size_t i = 0; i < samples.size(); i++) d += samples[i].duration;
    return d;
}
U64 Mp4Track::Bytes() const {
    U64 d = 0;
    for (size_t i = 0; i < samples.size(); i++) d += samples[i].size;
    return d;
}

// ------------------------------------------------------------------ reading
// Top-level box header at pos; false at end of file or when cut short.
static bool ReadTop(Mp4Source& src, U64 pos, U64 fsize, char* type, U64& size, U32& hdr) {
    unsigned char h[16];
    if (pos + 8 > fsize || !src.ReadAt(pos, h, 8)) return false;
    size = Be32(h);
    memcpy(type, h + 4, 4);
    type[4] = 0;
    hdr = 8;
    if (size == 1) {
        if (pos + 16 > fsize || !src.ReadAt(pos + 8, h + 8, 8)) return false;
        size = Be64(h + 8);
        hdr = 16;
    } else if (size == 0) size = fsize - pos;
    return size >= hdr;
}

struct TrexDefaults { U32 duration, size, flags; TrexDefaults() : duration(0), size(0), flags(0) {} };

static bool ParseMoov(const Str& moov, Mp4Track& t, TrexDefaults& trex, Str& err) {
    const unsigned char* p = (const unsigned char*)moov.data();
    U64 n = moov.size();
    BoxRef trak, mdia, mdhd, hdlr, minf, stbl, stsd, tkhd, mvex, b;
    if (!FindChild(p, n, "trak", trak)) { err = "no trak"; return false; }
    if (FindChild(trak.p, trak.size, "tkhd", tkhd) && tkhd.size >= 84) {
        U32 ver = tkhd.p[0];
        const unsigned char* q = tkhd.p + 4 + (ver == 1 ? 16 : 8);
        t.trackId = Be32(q);
        const unsigned char* wh = tkhd.p + tkhd.size - 8;
        t.width = Be32(wh);
        t.height = Be32(wh + 4);
    }
    if (!FindChild(trak.p, trak.size, "mdia", mdia) || !FindChild(mdia.p, mdia.size, "mdhd", mdhd) ||
        !FindChild(mdia.p, mdia.size, "hdlr", hdlr) || !FindChild(mdia.p, mdia.size, "minf", minf) ||
        !FindChild(minf.p, minf.size, "stbl", stbl) || !FindChild(stbl.p, stbl.size, "stsd", stsd)) {
        err = "incomplete trak";
        return false;
    }
    U32 ver = mdhd.p[0];
    if (mdhd.size < (ver == 1 ? 36u : 24u)) { err = "short mdhd"; return false; }
    t.timescale = Be32(mdhd.p + 4 + (ver == 1 ? 16 : 8));
    const unsigned char* lang = mdhd.p + 4 + (ver == 1 ? 28 : 16);
    t.lang = Str((const char*)lang, 2);
    if (hdlr.size < 12) { err = "short hdlr"; return false; }
    t.video = !memcmp(hdlr.p + 8, "vide", 4);
    if (!t.video && memcmp(hdlr.p + 8, "soun", 4)) { err = "not a video or sound track"; return false; }
    t.stsd = Str((const char*)stsd.p - 8, (size_t)stsd.size + 8);
    if (Be32((const unsigned char*)t.stsd.data()) != stsd.size + 8) { err = "large stsd"; return false; }
    if (!t.timescale) { err = "no timescale"; return false; }
    // edit list: the first non-empty edit's media_time
    BoxRef edts, elst;
    if (FindChild(trak.p, trak.size, "edts", edts) && FindChild(edts.p, edts.size, "elst", elst) &&
        elst.size >= 8) {
        U32 ev = elst.p[0], cnt = Be32(elst.p + 4);
        const unsigned char* e = elst.p + 8;
        U32 esz = ev == 1 ? 20 : 12;
        for (U32 i = 0; i < cnt && (U64)(e - elst.p) + esz <= elst.size; i++, e += esz) {
            long long mt = ev == 1 ? (long long)Be64(e + 8) : (long long)(int)Be32(e + 4);
            if (mt >= 0) { t.hasEdit = true; t.editMediaTime = mt; break; }
        }
    }
    if (FindChild(p, n, "mvex", mvex)) {
        const unsigned char* q = mvex.p;
        const unsigned char* end = mvex.p + mvex.size;
        while (NextBox(q, end, b)) {
            if (memcmp(b.type, "trex", 4) || b.size < 24) continue;
            if (Be32(b.p + 4) != t.trackId && t.trackId) continue;
            trex.duration = Be32(b.p + 12);
            trex.size = Be32(b.p + 16);
            trex.flags = Be32(b.p + 20);
        }
    }
    return true;
}

static bool IsSync(U32 flags) { return !(flags & 0x10000); }   // sample_is_non_sync_sample

// One moof (payload in memory, starting at file offset moofPos); appends samples.
// fileSize limits samples to bytes that are really there (a download in progress).
static bool ParseMoof(const Str& moof, U64 moofPos, U64 fileSize, const TrexDefaults& trex,
                      Mp4Track& t, Str& err, U64 dataShift) {
    const unsigned char* p = (const unsigned char*)moof.data() + 8;   // skip the moof header
    const unsigned char* end = (const unsigned char*)moof.data() + moof.size();
    BoxRef traf;
    while (NextBox(p, end, traf)) {
        if (memcmp(traf.type, "traf", 4)) continue;
        BoxRef tfhd;
        if (!FindChild(traf.p, traf.size, "tfhd", tfhd) || tfhd.size < 8) { err = "no tfhd"; return false; }
        U32 tf = Be32(tfhd.p) & 0xFFFFFF;
        const unsigned char* q = tfhd.p + 8;
        U64 base = moofPos;
        U32 dDur = trex.duration, dSize = trex.size, dFlags = trex.flags;
        U64 need = 8 + ((tf & 1) ? 8 : 0) + ((tf & 2) ? 4 : 0) + ((tf & 8) ? 4 : 0) +
                   ((tf & 0x10) ? 4 : 0) + ((tf & 0x20) ? 4 : 0);
        if (tfhd.size < need) { err = "short tfhd"; return false; }
        if (tf & 1) { base = Be64(q) - dataShift; q += 8; }
        if (tf & 2) q += 4;
        if (tf & 8) { dDur = Be32(q); q += 4; }
        if (tf & 0x10) { dSize = Be32(q); q += 4; }
        if (tf & 0x20) { dFlags = Be32(q); q += 4; }
        U64 next = base;               // where data goes on when a trun has no data offset
        // decode time: the fragment's tfdt, else on from the last sample
        U64 dts = t.samples.empty() ? 0 : t.samples.back().dts + t.samples.back().duration;
        BoxRef tfdt;
        if (FindChild(traf.p, traf.size, "tfdt", tfdt) && tfdt.size >= 8)
            dts = tfdt.p[0] == 1 && tfdt.size >= 12 ? Be64(tfdt.p + 4) : Be32(tfdt.p + 4);
        const unsigned char* r = traf.p;
        const unsigned char* rend = traf.p + traf.size;
        BoxRef trun;
        while (NextBox(r, rend, trun)) {
            if (memcmp(trun.type, "trun", 4)) continue;
            if (trun.size < 8) { err = "short trun"; return false; }
            U32 ver = trun.p[0];
            U32 fl = Be32(trun.p) & 0xFFFFFF;
            U32 count = Be32(trun.p + 4);
            const unsigned char* s = trun.p + 8;
            const unsigned char* send = trun.p + trun.size;
            U64 pos = next;
            if (fl & 1) {
                if (send - s < 4) { err = "short trun"; return false; }
                pos = base + (U64)(long long)(int)Be32(s);
                s += 4;
            }
            U32 firstFlags = dFlags;
            bool hasFirst = (fl & 4) != 0;
            if (hasFirst) {
                if (send - s < 4) { err = "short trun"; return false; }
                firstFlags = Be32(s);
                s += 4;
            }
            U32 per = ((fl & 0x100) ? 4 : 0) + ((fl & 0x200) ? 4 : 0) + ((fl & 0x400) ? 4 : 0) +
                      ((fl & 0x800) ? 4 : 0);
            if ((U64)(send - s) < (U64)per * count) { err = "short trun"; return false; }
            for (U32 i = 0; i < count; i++) {
                Mp4Sample m;
                m.duration = dDur;
                m.size = dSize;
                U32 flags = (i == 0 && hasFirst) ? firstFlags : dFlags;
                if (fl & 0x100) { m.duration = Be32(s); s += 4; }
                if (fl & 0x200) { m.size = Be32(s); s += 4; }
                if (fl & 0x400) { U32 f = Be32(s); s += 4; if (!(i == 0 && hasFirst)) flags = f; }
                if (fl & 0x800) { U32 c = Be32(s); s += 4; m.cts = ver ? (int)c : (int)(c & 0x7FFFFFFF); }
                m.sync = t.video ? IsSync(flags) : true;
                m.pos = pos;
                m.dts = dts;
                pos += m.size;
                if (pos > fileSize) return true;          // cut off here: keep what is complete
                t.samples.push_back(m);
                dts += m.duration;
            }
            next = pos;
        }
    }
    return true;
}

bool Mp4ReadFragmented(Mp4Source& src, Mp4Track& out, Str& err, U64 dataShift) {
    U64 fsize = src.Size(), pos = 0;
    TrexDefaults trex;
    bool haveMoov = false, sawMoof = false;
    char type[5];
    U64 size;
    U32 hdr;
    out.samples.clear();
    while (ReadTop(src, pos, fsize, type, size, hdr)) {
        if (!strcmp(type, "moov") || !strcmp(type, "moof")) {
            if (size > 16 * 1024 * 1024 || pos + size > fsize) break;   // absurd, or cut off
            Str box((size_t)size, '\0');
            if (!src.ReadAt(pos, &box[0], (size_t)size)) break;
            if (type[3] == 'v') {
                Str moov = box.substr(hdr);
                if (!ParseMoov(moov, out, trex, err)) return false;
                haveMoov = true;
            } else {
                if (!haveMoov) { err = "moof before moov"; return false; }
                sawMoof = true;
                if (hdr != 8) { err = "large moof"; return false; }
                if (!ParseMoof(box, pos, fsize, trex, out, err, dataShift)) return false;
            }
        }
        pos += size;
    }
    if (!haveMoov) { err = "no moov (not an MP4?)"; return false; }
    if (!sawMoof) { err = "not fragmented"; return false; }
    return true;
}

// ------------------------------------------------------------------ writing
static const U32 kMovieScale = 1000;

static U64 Rescale(U64 v, U32 from, U32 to) {
    if (from == to || !from) return v;
    return (v * to + from / 2) / from;
}

static Str Mvhd(U64 dur, U32 nextId) {
    bool v1 = dur > 0xFFFFFFFFull;
    Str s = FullBoxHead(v1, 0);
    if (v1) { Put64(s, 0); Put64(s, 0); Put32(s, kMovieScale); Put64(s, dur); }
    else { Put32(s, 0); Put32(s, 0); Put32(s, kMovieScale); Put32(s, (U32)dur); }
    Put32(s, 0x00010000);           // rate 1.0
    Put16(s, 0x0100);               // volume 1.0
    Zeros(s, 10);
    static const U32 m[9] = { 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000 };
    for (int i = 0; i < 9; i++) Put32(s, m[i]);
    Zeros(s, 24);
    Put32(s, nextId);
    return Box("mvhd", s);
}

static Str Tkhd(const Mp4Track& t, U32 id, U64 dur) {
    bool v1 = dur > 0xFFFFFFFFull;
    Str s = FullBoxHead(v1, 3);     // enabled, in movie
    if (v1) { Put64(s, 0); Put64(s, 0); Put32(s, id); Put32(s, 0); Put64(s, dur); }
    else { Put32(s, 0); Put32(s, 0); Put32(s, id); Put32(s, 0); Put32(s, (U32)dur); }
    Zeros(s, 8);
    Put16(s, 0);                    // layer
    Put16(s, t.video ? 0 : 1);      // alternate group
    Put16(s, t.video ? 0 : 0x0100); // volume
    Put16(s, 0);
    static const U32 m[9] = { 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000 };
    for (int i = 0; i < 9; i++) Put32(s, m[i]);
    Put32(s, t.video ? t.width : 0);
    Put32(s, t.video ? t.height : 0);
    return Box("tkhd", s);
}

// Layout facts the moov needs, worked out before anything is written.
struct TrackPlan {
    int shift;                 // added to every cts so none is negative
    bool anyCts, allSync;
    Vec<U32> chunkSamples;     // samples per chunk, in this track's chunk order
    Vec<U64> chunkOffsets;     // file offsets of those chunks
};

static Str Stbl(const Mp4Track& t, const TrackPlan& pl, bool co64) {
    Str stbl = t.stsd;
    // stts: run-length durations
    {
        Str s = FullBoxHead(0, 0);
        size_t at = s.size();
        Put32(s, 0);
        U32 runs = 0;
        for (size_t i = 0; i < t.samples.size();) {
            size_t j = i;
            while (j < t.samples.size() && t.samples[j].duration == t.samples[i].duration) j++;
            Put32(s, (U32)(j - i));
            Put32(s, t.samples[i].duration);
            runs++;
            i = j;
        }
        Set32(s, at, runs);
        stbl += Box("stts", s);
    }
    if (pl.anyCts) {
        Str s = FullBoxHead(0, 0);
        size_t at = s.size();
        Put32(s, 0);
        U32 runs = 0;
        for (size_t i = 0; i < t.samples.size();) {
            size_t j = i;
            while (j < t.samples.size() && t.samples[j].cts == t.samples[i].cts) j++;
            Put32(s, (U32)(j - i));
            Put32(s, (U32)(t.samples[i].cts + pl.shift));
            runs++;
            i = j;
        }
        Set32(s, at, runs);
        stbl += Box("ctts", s);
    }
    if (!pl.allSync) {
        Str s = FullBoxHead(0, 0);
        size_t at = s.size();
        Put32(s, 0);
        U32 n = 0;
        for (size_t i = 0; i < t.samples.size(); i++)
            if (t.samples[i].sync) { Put32(s, (U32)(i + 1)); n++; }
        Set32(s, at, n);
        stbl += Box("stss", s);
    }
    {   // stsc: runs of chunks with the same sample count
        Str s = FullBoxHead(0, 0);
        size_t at = s.size();
        Put32(s, 0);
        U32 runs = 0;
        for (size_t i = 0; i < pl.chunkSamples.size(); i++) {
            if (i && pl.chunkSamples[i] == pl.chunkSamples[i - 1]) continue;
            Put32(s, (U32)(i + 1));
            Put32(s, pl.chunkSamples[i]);
            Put32(s, 1);
            runs++;
        }
        Set32(s, at, runs);
        stbl += Box("stsc", s);
    }
    {
        Str s = FullBoxHead(0, 0);
        Put32(s, 0);
        Put32(s, (U32)t.samples.size());
        for (size_t i = 0; i < t.samples.size(); i++) Put32(s, t.samples[i].size);
        stbl += Box("stsz", s);
    }
    {
        Str s = FullBoxHead(0, 0);
        Put32(s, (U32)pl.chunkOffsets.size());
        for (size_t i = 0; i < pl.chunkOffsets.size(); i++) {
            if (co64) Put64(s, pl.chunkOffsets[i]);
            else Put32(s, (U32)pl.chunkOffsets[i]);
        }
        stbl += Box(co64 ? "co64" : "stco", s);
    }
    return Box("stbl", stbl);
}

static Str Trak(const Mp4Track& t, U32 id, const TrackPlan& pl, bool co64) {
    U64 mediaDur = t.Duration();
    // presentation starts at the first frame: the source's edit (if any) plus our cts shift
    long long start = (t.hasEdit ? t.editMediaTime : 0) + pl.shift;
    if (start < 0) start = 0;
    // the edit shows the whole media from `start` on (cutting the tail drops the last frames)
    U64 movieDur = Rescale(mediaDur, t.timescale, kMovieScale);
    Str trak = Tkhd(t, id, movieDur);
    if (start > 0) {
        bool v1 = movieDur > 0xFFFFFFFFull || (U64)start > 0x7FFFFFFFull;
        Str e = FullBoxHead(v1, 0);
        Put32(e, 1);
        if (v1) { Put64(e, movieDur); Put64(e, (U64)start); }
        else { Put32(e, (U32)movieDur); Put32(e, (U32)start); }
        Put32(e, 0x00010000);       // media rate 1.0
        trak += Box("edts", Box("elst", e));
    }
    Str mdia;
    {
        bool v1 = mediaDur > 0xFFFFFFFFull;
        Str s = FullBoxHead(v1, 0);
        if (v1) { Put64(s, 0); Put64(s, 0); Put32(s, t.timescale); Put64(s, mediaDur); }
        else { Put32(s, 0); Put32(s, 0); Put32(s, t.timescale); Put32(s, (U32)mediaDur); }
        if (t.lang.size() == 2) s += t.lang; else Put16(s, 0x55C4);   // 'und'
        Put16(s, 0);
        mdia += Box("mdhd", s);
    }
    {
        Str s = FullBoxHead(0, 0);
        Put32(s, 0);
        s.append(t.video ? "vide" : "soun", 4);
        Zeros(s, 12);
        const char* name = t.video ? "VideoHandler" : "SoundHandler";
        s.append(name, strlen(name) + 1);
        mdia += Box("hdlr", s);
    }
    Str minf;
    if (t.video) {
        Str s = FullBoxHead(0, 1);
        Zeros(s, 8);
        minf += Box("vmhd", s);
    } else {
        Str s = FullBoxHead(0, 0);
        Zeros(s, 4);
        minf += Box("smhd", s);
    }
    {
        Str url = FullBoxHead(0, 1);  // data in this file
        Str dref = FullBoxHead(0, 0);
        Put32(dref, 1);
        dref += Box("url ", url);
        minf += Box("dinf", Box("dref", dref));
    }
    minf += Stbl(t, pl, co64);
    mdia += Box("minf", minf);
    trak += Box("mdia", mdia);
    return Box("trak", trak);
}

Mp4Muxer::Mp4Muxer() : out_(0), ci_(0), si_(0), done_(0), total_(0), outSize_(0) {
    src_[0] = src_[1] = 0;
    trk_[0] = trk_[1] = 0;
}

bool Mp4Muxer::Start(Mp4Source& vsrc, const Mp4Track& v, Mp4Source& asrc, const Mp4Track& a,
                     Mp4Sink& out, Str& err) {
    src_[0] = &vsrc; src_[1] = &asrc;
    trk_[0] = &v; trk_[1] = &a;
    out_ = &out;
    chunks_.clear();
    ci_ = si_ = 0;
    done_ = 0;
    if (v.samples.empty() && a.samples.empty()) { err = "no samples"; return false; }
    if (!v.samples.empty() && !v.video) { err = "first input is not video"; return false; }
    if (!a.samples.empty() && a.video) { err = "second input is not audio"; return false; }

    // chunks of about one second, ordered by decode time across both tracks
    TrackPlan plan[2];
    size_t next[2] = { 0, 0 };
    U64 t0[2] = { 0, 0 };     // decode time of next sample, in its own timescale
    for (;;) {
        int k = -1;
        for (int i = 0; i < 2; i++) {
            if (next[i] >= trk_[i]->samples.size()) continue;
            if (k < 0) { k = i; continue; }
            // compare t0[i]/ts[i] < t0[k]/ts[k]
            if (t0[i] * trk_[k]->timescale < t0[k] * trk_[i]->timescale) k = i;
        }
        if (k < 0) break;
        const Mp4Track& t = *trk_[k];
        Chunk c;
        c.track = k;
        c.first = next[k];
        c.count = 0;
        U64 limit = t0[k] + t.timescale;   // one second
        while (next[k] < t.samples.size() && (c.count == 0 || t0[k] < limit)) {
            t0[k] += t.samples[next[k]].duration;
            next[k]++;
            c.count++;
        }
        chunks_.push_back(c);
        plan[k].chunkSamples.push_back((U32)c.count);
    }
    total_ = v.Bytes() + a.Bytes();
    for (int i = 0; i < 2; i++) {
        const Mp4Track& t = *trk_[i];
        int mn = 0;
        plan[i].anyCts = false;
        plan[i].allSync = true;
        for (size_t s = 0; s < t.samples.size(); s++) {
            if (t.samples[s].cts) plan[i].anyCts = true;
            if (t.samples[s].cts < mn) mn = t.samples[s].cts;
            if (!t.samples[s].sync) plan[i].allSync = false;
        }
        plan[i].shift = -mn;
    }
    // ftyp, then moov (its size does not depend on the offsets), then mdat
    Str ftyp;
    ftyp.append("isom", 4);
    Put32(ftyp, 0x200);
    ftyp.append("isomiso2avc1mp41", 16);
    ftyp = Box("ftyp", ftyp);
    bool co64 = total_ > 0xF0000000ull;
    bool bigMdat = total_ + 16 > 0xFFFFFFFFull;
    for (int pass = 0; pass < 2; pass++) {
        U64 moovSize = 0;
        if (pass == 1) {
            // offsets: first byte of mdat payload, then the chunks in order
            for (int i = 0; i < 2; i++) {
                plan[i].chunkOffsets.clear();
                for (size_t c = 0; c < plan[i].chunkSamples.size(); c++) plan[i].chunkOffsets.push_back(0);
            }
            U32 id = 1;
            Str m = Mvhd(0, 3);
            for (int i = 0; i < 2; i++) if (!trk_[i]->samples.empty()) m += Trak(*trk_[i], id++, plan[i], co64);
            moovSize = Box("moov", m).size();
            U64 pos = ftyp.size() + moovSize + (bigMdat ? 16 : 8);
            size_t idx[2] = { 0, 0 };
            for (size_t c = 0; c < chunks_.size(); c++) {
                int k = chunks_[c].track;
                plan[k].chunkOffsets[idx[k]++] = pos;
                for (size_t s = 0; s < chunks_[c].count; s++) pos += trk_[k]->samples[chunks_[c].first + s].size;
            }
            U64 dur = 0;
            for (int i = 0; i < 2; i++) {
                if (trk_[i]->samples.empty()) continue;
                U64 d = Rescale(trk_[i]->Duration(), trk_[i]->timescale, kMovieScale);
                if (d > dur) dur = d;
            }
            Str moov = Mvhd(dur, 3);
            id = 1;
            for (int i = 0; i < 2; i++) if (!trk_[i]->samples.empty()) moov += Trak(*trk_[i], id++, plan[i], co64);
            moov = Box("moov", moov);
            if (moov.size() != moovSize) { err = "moov size changed"; return false; }
            Str head = ftyp + moov;
            if (bigMdat) { Put32(head, 1); head.append("mdat", 4); Put64(head, total_ + 16); }
            else { Put32(head, (U32)(total_ + 8)); head.append("mdat", 4); }
            if (!out_->Write(head.data(), head.size())) { err = "write failed"; return false; }
            outSize_ = head.size() + total_;
        }
    }
    return true;
}

int Mp4Muxer::Step(size_t maxBytes, Str& err) {
    size_t budget = maxBytes;
    while (ci_ < chunks_.size()) {
        const Chunk& c = chunks_[ci_];
        const Mp4Track& t = *trk_[c.track];
        // a run of samples that are next to each other in the source: one read, one write
        size_t first = c.first + si_;
        U64 pos = t.samples[first].pos;
        U64 len = 0;
        size_t n = 0;
        U64 cap = budget < 256 * 1024 ? budget : 256 * 1024;
        while (si_ + n < c.count) {
            const Mp4Sample& s = t.samples[first + n];
            if (s.pos != pos + len) break;
            if (n && len + s.size > cap) break;
            len += s.size;
            n++;
        }
        if (buf_.size() < len) buf_ = Str((size_t)len, '\0');
        if (len && !src_[c.track]->ReadAt(pos, &buf_[0], (size_t)len)) { err = "read failed"; return -1; }
        if (len && !out_->Write(buf_.data(), (size_t)len)) { err = "write failed"; return -1; }
        done_ += len;
        si_ += n;
        if (si_ >= c.count) { ci_++; si_ = 0; }
        if (len >= budget) return ci_ < chunks_.size() ? 1 : 0;
        budget -= (size_t)len;
    }
    return 0;
}

bool Mp4Mux(Mp4Source& vsrc, Mp4Source& asrc, Mp4Sink& out, Str& err) {
    Mp4Track v, a;
    if (!Mp4ReadFragmented(vsrc, v, err)) { err = "video: " + err; return false; }
    if (!Mp4ReadFragmented(asrc, a, err)) { err = "audio: " + err; return false; }
    Mp4Muxer m;
    if (!m.Start(vsrc, v, asrc, a, out, err)) return false;
    int r;
    while ((r = m.Step(1 << 20, err)) > 0) {}
    return r == 0;
}

// ------------------------------------------------------------------ streaming helpers
size_t Mp4Index::Find(U64 ms) const {
    size_t k = 0;
    for (size_t i = 0; i < refs.size(); i++) {
        if (timescale && refs[i].time * 1000 / timescale <= ms) k = i;
        else break;
    }
    return k;
}

U64 Mp4Index::TotalMs() const {
    if (refs.empty() || !timescale) return 0;
    const Mp4IndexRef& r = refs.back();
    return (r.time + r.duration) * 1000 / timescale;
}

bool Mp4ReadIndex(Mp4Source& src, Mp4Index& out, Str& err) {
    U64 fsize = src.Size(), pos = 0;
    char type[5];
    U64 size;
    U32 hdr;
    out.refs.clear();
    while (ReadTop(src, pos, fsize, type, size, hdr)) {
        if (!strcmp(type, "moof")) break;
        if (!strcmp(type, "sidx")) {
            if (size > 4 * 1024 * 1024 || pos + size > fsize) { err = "sidx cut off"; return false; }
            Str box((size_t)size, '\0');
            if (!src.ReadAt(pos, &box[0], (size_t)size)) { err = "read failed"; return false; }
            const unsigned char* p = (const unsigned char*)box.data() + hdr;
            const unsigned char* end = (const unsigned char*)box.data() + box.size();
            if (end - p < 12) { err = "short sidx"; return false; }
            U32 ver = p[0];
            out.timescale = Be32(p + 8);
            p += 12;
            U64 ept, first;
            if (ver == 0) {
                if (end - p < 8) { err = "short sidx"; return false; }
                ept = Be32(p); first = Be32(p + 4); p += 8;
            } else {
                if (end - p < 16) { err = "short sidx"; return false; }
                ept = Be64(p); first = Be64(p + 8); p += 16;
            }
            if (end - p < 4) { err = "short sidx"; return false; }
            U32 count = ((U32)p[2] << 8) | p[3];
            p += 4;
            if ((U64)(end - p) < (U64)count * 12) { err = "short sidx"; return false; }
            U64 off = pos + size + first, t = ept;
            out.headEnd = off;
            for (U32 i = 0; i < count; i++, p += 12) {
                Mp4IndexRef r;
                r.size = Be32(p) & 0x7FFFFFFF;
                r.duration = Be32(p + 4);
                r.offset = off;
                r.time = t;
                if (Be32(p) & 0x80000000u) { err = "nested sidx"; return false; }
                out.refs.push_back(r);
                off += r.size;
                t += r.duration;
            }
            if (!out.timescale || out.refs.empty()) { err = "empty sidx"; return false; }
            return true;
        }
        pos += size;
    }
    err = "no sidx";
    return false;
}

U64 Mp4SampleMs(const Mp4Track& t, size_t i) {
    if (i >= t.samples.size() || !t.timescale) return 0;
    const Mp4Sample& s = t.samples[i];
    long long v = (long long)s.dts + s.cts - (t.hasEdit ? t.editMediaTime : 0);
    if (v < 0) v = 0;
    return (U64)v * 1000 / t.timescale;
}

U64 Mp4EndMs(const Mp4Track& t) {
    if (t.samples.empty() || !t.timescale) return 0;
    const Mp4Sample& s = t.samples.back();
    long long v = (long long)(s.dts + s.duration) - (t.hasEdit ? t.editMediaTime : 0);
    if (v < 0) v = 0;
    return (U64)v * 1000 / t.timescale;
}

size_t Mp4SyncAtOrBefore(const Mp4Track& v, U64 ms) {
    size_t k = 0;
    for (size_t i = 0; i < v.samples.size(); i++) {
        if (!v.samples[i].sync) continue;
        if (Mp4SampleMs(v, i) <= ms) k = i;
        else if (v.samples[i].dts * 1000 / (v.timescale ? v.timescale : 1) > ms + 2000) break;
    }
    return k;
}

void Mp4Slice(const Mp4Track& t, size_t first, size_t count, Mp4Track& out) {
    out.trackId = t.trackId;
    out.timescale = t.timescale;
    out.video = t.video;
    out.width = t.width;
    out.height = t.height;
    out.stsd = t.stsd;
    out.lang = t.lang;
    out.hasEdit = t.hasEdit;
    out.editMediaTime = t.editMediaTime;
    out.samples.clear();
    if (first > t.samples.size()) first = t.samples.size();
    if (count > t.samples.size() - first) count = t.samples.size() - first;
    for (size_t i = 0; i < count; i++) out.samples.push_back(t.samples[first + i]);
    if (count > 0 && (first > 0 || t.samples[0].dts > 0)) {   // not the stream's very start
        // the slice's media time starts at 0 with its first sample: a video slice starts its
        // presentation at that (sync) sample's composition time, audio at once
        out.hasEdit = t.video;
        out.editMediaTime = t.video ? t.samples[first].cts : 0;
    }
    // decode times restart at 0 in the written file; keep them relative for clarity
    U64 d0 = count ? out.samples[0].dts : 0;
    for (size_t i = 0; i < out.samples.size(); i++) out.samples[i].dts -= d0;
}

// the first audio frame whose middle is at or after ms
static size_t AudioAt(const Mp4Track& a, U64 ms) {
    size_t k = 0;
    while (k < a.samples.size()) {
        U64 st = Mp4SampleMs(a, k);
        U64 dur = a.timescale ? (U64)a.samples[k].duration * 1000 / a.timescale : 0;
        if (st + dur / 2 >= ms) break;
        k++;
    }
    return k;
}

bool Mp4PlanWindow(const Mp4Track& v, const Mp4Track& a, size_t vFrom, bool allDone, U64 minMs,
                   Mp4Window& w) {
    size_t nv = v.samples.size(), na = a.samples.size();
    if (vFrom >= nv) return false;
    w = Mp4Window();
    w.v0 = vFrom;
    // the video's very first window keeps the file's own start (a restarted stream does not)
    bool atStart = vFrom == 0 && v.samples[0].dts == 0;
    w.startMs = atStart ? 0 : Mp4SampleMs(v, vFrom);
    size_t end = nv;           // first video sample after the window
    if (!allDone) {
        U64 aEnd = Mp4EndMs(a);
        end = 0;
        for (size_t i = vFrom + 1; i < nv; i++) {
            if (!v.samples[i].sync) continue;
            if (Mp4SampleMs(v, i) > aEnd) break;
            end = i;
        }
        if (!end) return false;
    }
    w.vn = end - vFrom;
    w.endMs = end < nv ? Mp4SampleMs(v, end) : (Mp4EndMs(v) > Mp4EndMs(a) ? Mp4EndMs(v) : Mp4EndMs(a));
    w.last = allDone;
    if (!allDone && w.endMs < w.startMs + minMs) return false;
    // audio: frames from the one whose middle is at or after the start, to the same point at the end
    size_t a0 = atStart ? 0 : AudioAt(a, w.startMs);
    size_t a1 = allDone ? na : AudioAt(a, w.endMs);
    if (a1 < a0) a1 = a0;
    w.a0 = a0;
    w.an = a1 - a0;
    return true;
}

} // namespace yt
