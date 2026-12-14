// mp4window: the phone's streaming windows on a PC, for checks. Splits a video + audio pair into
// the MP4 windows the app plays one after another (each starts at a keyframe).
//   g++ -std=gnu++98 -O1 tools/mp4window.cpp core/mp4.cpp core/json.cpp -o mp4window
//   ./mp4window video.mp4 audio.mp4 outprefix [minMs]  -> outprefix.0.mp4, outprefix.1.mp4 ...
#include "../core/mp4.h"
#include <stdio.h>
#include <stdlib.h>
using namespace yt;
class FSrc : public Mp4Source {
public:
    explicit FSrc(const char* p) : f(fopen(p, "rb")), n(0) { if (f) { fseek(f, 0, SEEK_END); n = (U64)ftell(f); } }
    ~FSrc() { if (f) fclose(f); }
    U64 Size() { return n; }
    bool ReadAt(U64 pos, void* b, size_t len) { return f && !fseek(f, (long)pos, SEEK_SET) && fread(b, 1, len, f) == len; }
    FILE* f; U64 n;
};
class FSink : public Mp4Sink {
public:
    explicit FSink(FILE* f) : f(f) {}
    bool Write(const void* b, size_t len) { return fwrite(b, 1, len, f) == len; }
    FILE* f;
};
int main(int argc, char** argv) {
    if (argc < 4) { fprintf(stderr, "usage: mp4window video.mp4 audio.mp4 outprefix [minMs]\n"); return 2; }
    FSrc v(argv[1]), a(argv[2]);
    if (!v.f || !a.f) { fprintf(stderr, "cannot open input\n"); return 1; }
    U64 minMs = argc > 4 ? (U64)atoi(argv[4]) : 500;
    Mp4Track tv, ta;
    Str err;
    if (!Mp4ReadFragmented(v, tv, err) || !Mp4ReadFragmented(a, ta, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    size_t from = 0;
    for (int n = 0;; n++) {
        Mp4Window w;
        if (!Mp4PlanWindow(tv, ta, from, false, minMs, w) && !Mp4PlanWindow(tv, ta, from, true, minMs, w)) break;
        Mp4Track sv, sa;
        Mp4Slice(tv, w.v0, w.vn, sv);
        Mp4Slice(ta, w.a0, w.an, sa);
        char name[512];
        snprintf(name, sizeof(name), "%s.%d.mp4", argv[3], n);
        FILE* o = fopen(name, "wb");
        if (!o) return 1;
        FSink s(o);
        Mp4Muxer m;
        if (!m.Start(v, sv, a, sa, s, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
        int r;
        while ((r = m.Step(1 << 20, err)) > 0) {}
        fclose(o);
        if (r < 0) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
        printf("%s %llu-%llu ms, %u video + %u audio\n", name, w.startMs, w.endMs, (unsigned)w.vn, (unsigned)w.an);
        if (w.last) break;
        from = w.v0 + w.vn;
    }
    return 0;
}
