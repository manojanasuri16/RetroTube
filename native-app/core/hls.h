// HLS helpers (port of ytm.hls_segments and the packed-audio part of adts.py).
// Portable C++98: no Symbian headers.
#ifndef YT_HLS_H
#define YT_HLS_H

#include "ytstr.h"

#include <stddef.h>

namespace yt {

struct Segment {
    double start;      // seconds from the start of the playlist
    double duration;   // from #EXTINF (0 when missing)
    Str uri;   // resolved against the playlist URL when one was given
};

struct Playlist {
    Vec<Segment> segments;
    double total;          // sum of durations, seconds
    bool ended;            // #EXT-X-ENDLIST seen
    Str mapUri;    // #EXT-X-MAP URI (init section), "" if none
    Playlist() : total(0), ended(false) {}
};

// Parses a media playlist. base = the playlist's URL; relative segment URIs are
// resolved against it (empty base: left as they are). Returns true when there is
// at least one segment.
bool ParseM3u8(const Str& text, const Str& base, Playlist& out);

// Segments only, no base resolution (the ARCH signature). Returns true when there
// is at least one segment.
bool ParseM3u8(const Str& text, Vec<Segment>& segs);

// Length of the leading ID3 tags of a packed-audio segment (all stacked tags,
// footers included). Result is in [0, n].
size_t StripId3(const unsigned char* in, size_t n);

// Copies a packed-audio segment without its leading ID3 tags to out (out must
// hold n bytes). Returns the bytes written.
size_t FilterSegment(const unsigned char* in, size_t n, unsigned char* out);

// Validates a run of ADTS frames. Returns false when the data is not ADTS
// (bad syncword, sample-rate index or frame length). frames = AAC frames,
// rate = sample rate of the first frame (0 when there are none).
bool CountAdtsFrames(const unsigned char* in, size_t n, size_t& frames, unsigned int& rate);

// Writes the 7-byte ADTS header (no CRC) for an AAC frame of payloadLen bytes.
// objectType 1..4 (AAC LC is 2), sfi = sample-rate index, channels 0..7.
void AdtsHeader(unsigned int objectType, unsigned int sfi, unsigned int channels,
                size_t payloadLen, unsigned char out[7]);

}  // namespace yt

#endif
