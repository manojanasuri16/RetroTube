// Port of ytm.hls_segments (pys60/ytm.py) and the packed-audio helpers of
// pys60/adts.py.
#include "hls.h"

#include <stdlib.h>
#include <string.h>

namespace yt {
namespace {

const unsigned int kSampleRates[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                       22050, 16000, 12000, 11025, 8000, 7350};

bool IsSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

Str Trim(const Str& s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && IsSpace(s[a])) a++;
    while (b > a && IsSpace(s[b - 1])) b--;
    return s.substr(a, b - a);
}

bool StartsWith(const Str& s, const char* prefix) {
    return s.size() >= strlen(prefix) && memcmp(s.c_str(), prefix, strlen(prefix)) == 0;
}

// Python: if '://' not in line and base: base[:rindex('/')+1] + line
Str Resolve(const Str& line, const Str& base) {
    if (base.empty() || line.find("://") != Str::npos) return line;
    size_t slash = Str::npos;
    for (size_t i = 0; i < base.size(); i++) if (base[i] == '/') slash = i;
    if (slash == Str::npos) return line;
    return base.substr(0, slash + 1) + line;
}

// "#EXTINF:<seconds>,<title>" -> seconds; 0 when the number does not parse.
double ExtinfSeconds(const Str& rest) {
    Str num = Trim(rest.substr(0, rest.find(',')));
    if (num.empty()) return 0.0;
    char* end = 0;
    double v = strtod(num.c_str(), &end);
    if (end == num.c_str() || *end != '\0') return 0.0;
    return v;
}

// Value of ATTR="..." in an attribute list, or "" when missing.
Str Attr(const Str& line, const char* name) {
    Str key = Str(name) + "=\"";
    size_t a = line.find(key);
    if (a == Str::npos) return Str();
    a += key.size();
    size_t b = line.find('"', a);
    if (b == Str::npos) return Str();
    return line.substr(a, b - a);
}

}  // namespace

bool ParseM3u8(const Str& text, const Str& base, Playlist& out) {
    out.segments.clear();
    out.total = 0;
    out.ended = false;
    out.mapUri.clear();

    double at = 0.0;
    double dur = 0.0;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        size_t stop = (nl == Str::npos) ? text.size() : nl;
        Str line = Trim(text.substr(pos, stop - pos));
        pos = stop + 1;

        if (StartsWith(line, "#EXTINF:")) {
            dur = ExtinfSeconds(line.substr(8));
        } else if (StartsWith(line, "#EXT-X-MAP:")) {
            Str uri = Attr(line, "URI");
            if (!uri.empty()) out.mapUri = Resolve(uri, base);
        } else if (line == "#EXT-X-ENDLIST") {
            out.ended = true;
        } else if (!line.empty() && line[0] != '#') {
            Segment s;
            s.start = at;
            s.duration = dur;
            s.uri = Resolve(line, base);
            out.segments.push_back(s);
            at += dur;
            dur = 0.0;
        }
    }
    out.total = at;
    return !out.segments.empty();
}

bool ParseM3u8(const Str& text, Vec<Segment>& segs) {
    Playlist p;
    bool ok = ParseM3u8(text, Str(), p);
    segs = p.segments;
    return ok;
}

size_t StripId3(const unsigned char* in, size_t n) {
    size_t off = 0;
    while (n - off >= 10 && in[off] == 'I' && in[off + 1] == 'D' && in[off + 2] == '3') {
        const unsigned char* h = in + off;
        size_t tag = (static_cast<size_t>(h[6] & 0x7F) << 21) | (static_cast<size_t>(h[7] & 0x7F) << 14) |
                     (static_cast<size_t>(h[8] & 0x7F) << 7) | static_cast<size_t>(h[9] & 0x7F);
        if (h[5] & 0x10) tag += 10;  // footer
        off += 10 + tag;
        if (off > n) off = n;
    }
    return off;
}

size_t FilterSegment(const unsigned char* in, size_t n, unsigned char* out) {
    size_t off = StripId3(in, n);
    memcpy(out, in + off, n - off);
    return n - off;
}

bool CountAdtsFrames(const unsigned char* in, size_t n, size_t& frames, unsigned int& rate) {
    frames = 0;
    rate = 0;
    size_t pos = 0;
    while (pos + 7 <= n) {
        const unsigned char* h = in + pos;
        if (h[0] != 0xFF || (h[1] & 0xF6) != 0xF0) return false;
        if (!rate) {
            unsigned int sfi = (h[2] >> 2) & 0x0F;
            if (sfi >= 13) return false;
            rate = kSampleRates[sfi];
        }
        size_t flen = ((h[3] & 0x03) << 11) | (static_cast<size_t>(h[4]) << 3) | (h[5] >> 5);
        if (flen < 7) return false;
        frames += (h[6] & 0x03) + 1;
        pos += flen;
    }
    return true;
}

void AdtsHeader(unsigned int objectType, unsigned int sfi, unsigned int channels,
                size_t payloadLen, unsigned char out[7]) {
    size_t n = payloadLen + 7;
    out[0] = 0xFF;
    out[1] = 0xF1;
    out[2] = static_cast<unsigned char>((((objectType - 1) & 3) << 6) | (sfi << 2) |
                                        ((channels >> 2) & 1));
    out[3] = static_cast<unsigned char>(((channels & 3) << 6) | ((n >> 11) & 3));
    out[4] = static_cast<unsigned char>((n >> 3) & 0xFF);
    out[5] = static_cast<unsigned char>(((n & 7) << 5) | 0x1F);
    out[6] = 0xFC;
}

}  // namespace yt
