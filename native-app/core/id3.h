// ID3 tags and song names for local music (port of the ID3 parts of pys60/localmusic.py).
// All text is UTF-8. Portable C++98: no Symbian headers.
#ifndef YT_ID3_H
#define YT_ID3_H

#include "ytstr.h"

#include <stddef.h>

namespace yt {

struct Tags {
    Str title;   // empty when absent
    Str artist;
    Str album;
};

// data = start of an ID3v2.2/2.3/2.4 tag ("ID3" at data[0]), len = bytes available.
// Reads at most min(tag size, 65536) bytes of body. Appends found fields to out
// (first occurrence wins). Returns true if a field was found.
bool ReadTagsV2(const unsigned char* data, size_t len, Tags& out);

// tag = the last 128 bytes of a file (ID3v1). Returns true if a field was found.
bool ReadTagsV1(const unsigned char* tag, Tags& out);

// Reads tags from a file: ID3v2 at the start, ID3v1 at the end if v2 gave nothing.
// out is cleared first. Never throws. Returns true if any field was found.
bool ReadTagsFile(const char* path, Tags& out);

// Full ID3v2.3 tag (bytes, UTF-8 text re-encoded as UTF-16 with BOM) with
// TIT2, TPE1 and, when album is non-empty, TALB.
Str Id3v23Header(const Str& title, const Str& artist,
                         const Str& album);

// "Artist - Title" from a file name without the directory: strips the extension,
// '_' becomes ' ', a leading track number ("03 - ", "03. ") is dropped.
// No ' - ' separator gives artist "" and title = the whole stem.
void NameParts(const Str& fname, Str& artist, Str& title);

// Makes a name FAT-safe: \ / : * ? " < > | and CR LF TAB become spaces, runs of
// spaces collapse, leading/trailing spaces and dots go, at most 60 characters.
Str SafeName(const Str& s);

// "Artist - Title.aac" (both parts), else "Title.aac", else "<id>.aac" or "song.aac".
Str SongFilename(const Str& title, const Str& artist,
                         const Str& id);

// Stable id for a file path: "loc:%08x" (djb2-xor over code points; ASCII lower-case only).
Str MakeId(const Str& path);

// True for ids made by MakeId.
bool IsLocalId(const Str& id);

}  // namespace yt

#endif
