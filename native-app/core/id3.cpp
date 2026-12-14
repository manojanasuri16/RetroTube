// Port of the ID3 parts of pys60/localmusic.py.
#include "id3.h"

#include <stdio.h>
#include <string.h>

namespace yt {
namespace {

const size_t kMaxBody = 65536;

bool IsSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

// Trim ASCII whitespace (Python str.strip() without arguments).
Str Trim(const Str& s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && IsSpace(s[a])) a++;
    while (b > a && IsSpace(s[b - 1])) b--;
    return s.substr(a, b - a);
}

// Strip any of the characters in set from both ends.
Str StripSet(const Str& s, const char* set) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && strchr(set, s[a]) && s[a]) a++;
    while (b > a && strchr(set, s[b - 1]) && s[b - 1]) b--;
    return s.substr(a, b - a);
}

void AppendUtf8(Str& out, unsigned int cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Next code point of a UTF-8 string at i (advances i). Bad bytes give U+FFFD.
unsigned int NextCp(const Str& s, size_t& i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
        i++;
        return c;
    }
    size_t len = 0;
    if ((c & 0xE0) == 0xC0 && c >= 0xC2) len = 2;
    else if ((c & 0xF0) == 0xE0) len = 3;
    else if ((c & 0xF8) == 0xF0 && c <= 0xF4) len = 4;
    if (len == 0 || i + len > s.size()) {
        i++;
        return 0xFFFD;
    }
    unsigned int v = c & (0xFF >> (len + 1));
    for (size_t k = 1; k < len; k++) {
        unsigned char cc = static_cast<unsigned char>(s[i + k]);
        if ((cc & 0xC0) != 0x80) {
            i++;
            return 0xFFFD;
        }
        v = (v << 6) | (cc & 0x3F);
    }
    i += len;
    return v;
}

// Strict UTF-8 check + copy (Python's utf-8 codec). False on any error.
bool CopyUtf8Strict(const unsigned char* b, size_t n, Str& out) {
    size_t i = 0;
    while (i < n) {
        unsigned char c = b[i];
        size_t len;
        unsigned int cp;
        if (c < 0x80) { out += static_cast<char>(c); i++; continue; }
        if (c >= 0xC2 && c <= 0xDF) { len = 2; cp = c & 0x1F; }
        else if (c >= 0xE0 && c <= 0xEF) { len = 3; cp = c & 0x0F; }
        else if (c >= 0xF0 && c <= 0xF4) { len = 4; cp = c & 0x07; }
        else return false;
        if (i + len > n) return false;
        for (size_t k = 1; k < len; k++) {
            if ((b[i + k] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (b[i + k] & 0x3F);
        }
        if ((len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)))
            return false;
        if (cp >= 0xD800 && cp <= 0xDFFF) return false;
        out.append(reinterpret_cast<const char*>(b + i), len);
        i += len;
    }
    return true;
}

void AppendLatin1(Str& out, const unsigned char* b, size_t n) {
    for (size_t i = 0; i < n; i++) AppendUtf8(out, b[i]);
}

// UTF-16 units -> UTF-8. False on unpaired surrogates or an odd byte count.
bool Utf16ToUtf8(const unsigned char* b, size_t n, bool bigEndian, Str& out) {
    if (n % 2) return false;
    size_t i = 0;
    while (i < n) {
        unsigned int u = bigEndian ? (b[i] << 8 | b[i + 1]) : (b[i + 1] << 8 | b[i]);
        i += 2;
        if (u >= 0xDC00 && u <= 0xDFFF) return false;
        if (u >= 0xD800 && u <= 0xDBFF) {
            if (i + 2 > n) return false;
            unsigned int w = bigEndian ? (b[i] << 8 | b[i + 1]) : (b[i + 1] << 8 | b[i]);
            if (w < 0xDC00 || w > 0xDFFF) return false;
            i += 2;
            u = 0x10000 + ((u - 0xD800) << 10) + (w - 0xDC00);
        }
        AppendUtf8(out, u);
    }
    return true;
}

// Text frame body (encoding byte + text) -> UTF-8 text, NULs as spaces, trimmed.
Str TextFrame(const unsigned char* d, size_t n) {
    if (n == 0) return Str();
    unsigned int enc = d[0];
    const unsigned char* b = d + 1;
    size_t m = n - 1;
    Str s;
    bool ok = true;
    if (enc == 1) {
        // BOM decides the order; without one Python assumes native (little-endian).
        bool be = false;
        if (m >= 2 && b[0] == 0xFF && b[1] == 0xFE) {
            b += 2;
            m -= 2;
        } else if (m >= 2 && b[0] == 0xFE && b[1] == 0xFF) {
            b += 2;
            m -= 2;
            be = true;
        }
        ok = Utf16ToUtf8(b, m, be, s);
    } else if (enc == 2) {
        ok = Utf16ToUtf8(b, m, true, s);
    } else if (enc == 3) {
        ok = CopyUtf8Strict(b, m, s);
    } else {
        ok = false;  // ISO-8859-1 and anything unknown
    }
    if (!ok) {
        s.clear();
        AppendLatin1(s, b, m);
    }
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\0') s[i] = ' ';
    }
    return Trim(s);
}

unsigned int Be32(const unsigned char* p) {
    return (static_cast<unsigned int>(p[0]) << 24) | (static_cast<unsigned int>(p[1]) << 16) |
           (static_cast<unsigned int>(p[2]) << 8) | p[3];
}

// Synchsafe 4-byte int, as read by the tag reader (no masking, like the Python).
unsigned int Synch(const unsigned char* p) {
    return (static_cast<unsigned int>(p[0]) << 21) | (static_cast<unsigned int>(p[1]) << 14) |
           (static_cast<unsigned int>(p[2]) << 7) | p[3];
}

// Key of a frame id (v2.2 3-char and v2.3/2.4 4-char ids), or 0.
const char* FrameKey(const unsigned char* id, size_t n) {
    Str s(reinterpret_cast<const char*>(id), n);
    if (s == "TIT2" || s == "TT2") return "title";
    if (s == "TPE1" || s == "TP1") return "artist";
    if (s == "TALB" || s == "TAL") return "album";
    return 0;
}

}  // namespace

bool ReadTagsV2(const unsigned char* data, size_t len, Tags& out) {
    if (len < 10 || data[0] != 'I' || data[1] != 'D' || data[2] != '3') return false;
    const int ver = data[3];
    size_t bodyLen = Synch(data + 6);
    if (bodyLen > kMaxBody) bodyLen = kMaxBody;
    if (bodyLen > len - 10) bodyLen = len - 10;
    const unsigned char* d = data + 10;

    bool found = false;
    size_t pos = 0;
    while (pos + 10 <= bodyLen) {
        const unsigned char* fid;
        size_t idLen;
        size_t n;
        if (ver == 2) {
            fid = d + pos;
            idLen = 3;
            n = (static_cast<size_t>(d[pos + 3]) << 16) | (static_cast<size_t>(d[pos + 4]) << 8) |
                d[pos + 5];
            pos += 6;
        } else {
            fid = d + pos;
            idLen = 4;
            n = (ver == 4) ? Synch(d + pos + 4) : Be32(d + pos + 4);
            pos += 10;
        }
        if (n == 0 || fid[0] == 0) break;
        if (n > bodyLen - pos) n = bodyLen - pos;
        const unsigned char* body = d + pos;
        pos += n;
        const char* key = FrameKey(fid, idLen);
        if (!key) continue;
        Str* field = 0;
        if (strcmp(key, "title") == 0) field = &out.title;
        else if (strcmp(key, "artist") == 0) field = &out.artist;
        else field = &out.album;
        if (!field->empty()) continue;
        Str t = TextFrame(body, n);
        if (!t.empty()) {
            *field = t;
            found = true;
        }
    }
    return found;
}

bool ReadTagsV1(const unsigned char* tag, Tags& out) {
    if (memcmp(tag, "TAG", 3) != 0) return false;
    struct Span { size_t a, b; Str* field; };
    Span spans[3] = {{3, 33, &out.title}, {33, 63, &out.artist}, {63, 93, &out.album}};
    bool found = false;
    for (int i = 0; i < 3; i++) {
        Str t;
        AppendLatin1(t, tag + spans[i].a, spans[i].b - spans[i].a);
        for (size_t k = 0; k < t.size(); k++) {
            if (t[k] == '\0') t[k] = ' ';
        }
        t = Trim(t);
        if (!t.empty()) {
            *spans[i].field = t;
            found = true;
        }
    }
    return found;
}

bool ReadTagsFile(const char* path, Tags& out) {
    out = Tags();
    FILE* f = fopen(path, "rb");
    if (!f) return false;

    unsigned char head[10];
    if (fread(head, 1, 10, f) == 10 && memcmp(head, "ID3", 3) == 0) {
        size_t want = Synch(head + 6);
        if (want > kMaxBody) want = kMaxBody;
        unsigned char* buf = new unsigned char[10 + want];
        memcpy(buf, head, 10);
        size_t got = fread(buf + 10, 1, want, f);
        ReadTagsV2(buf, 10 + got, out);
        delete[] buf;
    }

    bool any = !out.title.empty() || !out.artist.empty() || !out.album.empty();
    if (!any) {
        unsigned char v1[128];
        if (fseek(f, -128, SEEK_END) == 0 && fread(v1, 1, 128, f) == 128) {
            ReadTagsV1(v1, out);
        }
    }
    fclose(f);
    return !out.title.empty() || !out.artist.empty() || !out.album.empty();
}

namespace {

// UTF-8 -> UTF-16LE bytes, with a BOM first (Python's utf-16-le with u'﻿').
void Utf16LeWithBom(const Str& s, Str& out) {
    out += '\xFF';
    out += '\xFE';
    size_t i = 0;
    while (i < s.size()) {
        unsigned int cp = NextCp(s, i);
        unsigned int units[2];
        int count = 1;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            units[0] = 0xD800 + (cp >> 10);
            units[1] = 0xDC00 + (cp & 0x3FF);
            count = 2;
        } else {
            units[0] = cp;
        }
        for (int k = 0; k < count; k++) {
            out += static_cast<char>(units[k] & 0xFF);
            out += static_cast<char>(units[k] >> 8);
        }
    }
}

void AppendFrame(Str& out, const char* fid, const Str& text) {
    Str body;
    body += '\x01';  // UTF-16 with BOM
    Utf16LeWithBom(text, body);
    size_t n = body.size();
    out += fid;
    out += static_cast<char>((n >> 24) & 0xFF);
    out += static_cast<char>((n >> 16) & 0xFF);
    out += static_cast<char>((n >> 8) & 0xFF);
    out += static_cast<char>(n & 0xFF);
    out += '\0';
    out += '\0';
    out += body;
}

}  // namespace

Str Id3v23Header(const Str& title, const Str& artist,
                         const Str& album) {
    Str frames;
    AppendFrame(frames, "TIT2", title);
    AppendFrame(frames, "TPE1", artist);
    if (!album.empty()) AppendFrame(frames, "TALB", album);

    size_t n = frames.size();
    Str out("ID3\x03\x00\x00", 6);
    out += static_cast<char>((n >> 21) & 0x7F);
    out += static_cast<char>((n >> 14) & 0x7F);
    out += static_cast<char>((n >> 7) & 0x7F);
    out += static_cast<char>(n & 0x7F);
    out += frames;
    return out;
}

void NameParts(const Str& fname, Str& artist, Str& title) {
    Str stem = fname;
    size_t dot = Str::npos;
    for (size_t i = 0; i < stem.size(); i++) if (stem[i] == '.') dot = i;
    if (dot != Str::npos && dot > 0) stem = stem.substr(0, dot);
    for (size_t i = 0; i < stem.size(); i++) {
        if (stem[i] == '_') stem[i] = ' ';
    }
    stem = Trim(stem);

    // leading track number: "03 - Title", "03. Title"
    size_t j = 0;
    while (j < stem.size() && stem[j] >= '0' && stem[j] <= '9') j++;
    if (j > 0 && j <= 3 && j < stem.size() &&
        (stem[j] == ' ' || stem[j] == '.' || stem[j] == '-')) {
        Str rest = StripSet(stem.substr(j), " .-");
        if (!rest.empty()) stem = rest;
    }

    size_t sep = stem.find(" - ");
    if (sep != Str::npos) {
        Str a = Trim(stem.substr(0, sep));
        Str t = Trim(stem.substr(sep + 3));
        if (!a.empty() && !t.empty()) {
            artist = a;
            title = t;
            return;
        }
    }
    artist.clear();
    title = stem;
}

Str SafeName(const Str& s) {
    Str mid;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        bool bad = c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' ||
                   c == '<' || c == '>' || c == '|' || c == '\r' || c == '\n' || c == '\t';
        if (bad) {
            mid += ' ';
        } else {
            mid += c;
        }
    }
    Str out = StripSet(mid, " .");
    Str collapsed;
    for (size_t i = 0; i < out.size(); i++) {
        if (out[i] == ' ' && !collapsed.empty() && collapsed[collapsed.size() - 1] == ' ') continue;
        collapsed += out[i];
    }
    // at most 60 characters (code points)
    size_t i = 0;
    size_t count = 0;
    while (i < collapsed.size()) {
        size_t start = i;
        NextCp(collapsed, i);
        if (++count > 60) return collapsed.substr(0, start);
    }
    return collapsed;
}

Str SongFilename(const Str& title, const Str& artist,
                         const Str& id) {
    Str t = SafeName(title);
    Str a = SafeName(artist);
    if (!t.empty() && !a.empty()) return a + " - " + t + ".aac";
    if (!t.empty()) return t + ".aac";
    return (id.empty() ? Str("song") : id) + ".aac";
}

Str MakeId(const Str& path) {
    unsigned int h = 5381;
    size_t i = 0;
    while (i < path.size()) {
        unsigned int cp = NextCp(path, i);
        if (cp >= 'A' && cp <= 'Z') cp += 32;
        h = (h * 33) ^ cp;  // unsigned 32-bit wrap == Python's & 0xffffffff
    }
    char buf[16];
    sprintf(buf, "loc:%08x", h);
    return Str(buf);
}

bool IsLocalId(const Str& id) {
    return id.size() >= 4 && memcmp(id.c_str(), "loc:", 4) == 0;
}

}  // namespace yt
