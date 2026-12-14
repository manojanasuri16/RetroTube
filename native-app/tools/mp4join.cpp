// mp4join: the phone's MP4 joiner on a PC, for checks.
//   g++ -std=gnu++98 -O1 tools/mp4join.cpp core/mp4.cpp core/json.cpp -o mp4join
//   ./mp4join video.mp4 audio.mp4 out.mp4      (YouTube itag 134/135 + 140 downloads)
#include "../core/mp4.h"
#include <stdio.h>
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
    if (argc != 4) { fprintf(stderr, "usage: mp4join video.mp4 audio.mp4 out.mp4\n"); return 2; }
    FSrc v(argv[1]), a(argv[2]);
    if (!v.f || !a.f) { fprintf(stderr, "cannot open input\n"); return 1; }
    FILE* o = fopen(argv[3], "wb");
    if (!o) { fprintf(stderr, "cannot write %s\n", argv[3]); return 1; }
    FSink s(o);
    Str err;
    bool ok = Mp4Mux(v, a, s, err);
    fclose(o);
    if (!ok) { fprintf(stderr, "mp4join: %s\n", err.c_str()); return 1; }
    printf("wrote %s\n", argv[3]);
    return 0;
}
