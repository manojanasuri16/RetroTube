// RetroYTM core: YouTube Music request builders + response parsers (port of pys60/ytm.py).
// Portable C++98, no I/O, no exceptions, namespace yt. See json.h for the Str decision.
//
// Builders return a Request {url, headers (CRLF-joined "Name: value"), body (JSON UTF-8, "" for GET)}.
// All text is UTF-8. Parsers take the raw response body and return false when it is not valid JSON
// (or, for the few that can refuse, when the answer says so).
#ifndef YT_YTM_H
#define YT_YTM_H

#include "ytstr.h"
#include "json.h"

namespace yt {

enum Kind { KOther, KSong, KVideo, KAlbum, KPlaylist, KArtist, KMood, KChip };
const char* KindName(Kind k);          // "song", "video", "album", "playlist", "artist", "other", "mood", "chip"

struct Item {
    Kind kind;
    Str id;        // videoId (song/video) or browseId (album/playlist/artist/mood/chip)
    Str title;
    Str sub;       // second line (artist . album . year ...)
    Str artist;    // first artist name, may be ""
    Str dur;       // "3:45" or ""
    Str thumb;     // thumbnail URL, "" when none
    Str avatar;    // channel picture URL (videos), "" when none
    Str plid;      // playlistId to play it in (album/playlist), may be ""
    Str params;    // mood / chip browse params
    unsigned long color;   // mood button colour (0xRRGGBB)
    int durSecs;           // DurSeconds(dur)
    Item() : kind(KOther), color(0), durSecs(0) {}
};

struct Shelf {
    Str title, strap, cont;   // cont: continuation token or ""
    bool list;                        // true: vertical song list; false: horizontal row of tiles
    bool contNew;                     // cont came from a continuationItemRenderer (BrowseMoreRequest form)
    Vec<Item> items;
    Shelf() : list(false), contNew(false) {}
};

struct Home {
    Vec<Shelf> shelves;
    Str cont;
    Vec<Item> chips;          // kind KChip, id = browseId, params
};

struct Page {                         // album / artist / playlist / related
    Str title, sub, thumb, plid;
    Vec<Shelf> shelves;       // first list shelf holds the tracks
};

struct NextInfo {
    Vec<Item> items;          // queue, current song first
    Str related, lyrics;      // browse ids of the Related (MPTR) / Lyrics (MPLY) tabs
};

struct LyricLine { long ms; Str text; };
struct Lyrics {
    bool synced;
    Vec<LyricLine> lines;
    Lyrics() : synced(false) {}
};

struct PlayerInfo {
    Str status, reason, url, title, author, hls, track;
    long length;                 // contentLength of the itag-140 stream
    long durationMs;
    long expires;                     // expiresInSeconds
    int itag;                         // 140 when url is set, else 0
    bool hasLoudness;
    double loudness;
    PlayerInfo() : length(0), durationMs(0), expires(0), itag(0), hasLoudness(false), loudness(0) {}
};

struct Account { Str name, handle, photo; };

struct Request { Str url, headers, body; };

// Mutable per-app state, passed to every builder.
struct Session {
    Str visitor;              // visitorData from music.youtube.com ("" until fetched)
    Str version;              // WEB_REMIX client version override ("" = built-in)
    Str cookie;               // signed-in cookie header (never log it); "" = signed out
    long now;                         // unix seconds for SAPISIDHASH; 0 = time(0)
    Session() : now(0) {}
};

struct Client {                       // player client chain entry
    Str name, id, version, mode /* "hls" | "direct" */, make, model, os, osVersion, ua;
    int sdk;                          // androidSdkVersion, 0 = none
    Client() : sdk(0) {}
};

// ---- crypto / helpers
Str Sha1Hex(const Str& data);                 // lowercase hex
Str SapisidOf(const Str& cookie);            // "" when not signed in
int DurSeconds(const Str& text);                     // "3:45" -> 225, "" -> 0
Str ThumbUrl(const Json& thumbs, int size);          // best square URL of ~size px
Str UrlEncode(const Str& utf8);              // RFC3986 unreserved kept

// ---- requests
Request SessionRequest();                                     // GET music.youtube.com (visitor id page)
void ParseSession(const Str& html, Str& visitor, Str& version);
Request SearchRequest(const Session& s, const Str& query, const char* filter = "songs");
                                     // filter: songs videos albums artists playlists ("" = none)
Request SearchMoreRequest(const Session& s, const Str& token);
Request BrowseRequest(const Session& s, const Str& browseId, const Str& params = "");
Request HomeRequest(const Session& s);
Request ExploreRequest(const Session& s);
Request HomeMoreRequest(const Session& s, const Str& token);
// next page of a playlist's songs (Shelf::cont / contNew of a browse page)
Request BrowseMoreRequest(const Session& s, const Str& token, bool isNew);
Request NextRequest(const Session& s, const Str& videoId, const Str& playlistId);
Request SuggestRequest(const Session& s, const Str& text);
Request PlayerRequest(const Session& s, const Client& c, const Str& videoId);
Str StreamHeaders(const Str& ua);            // "User-Agent: ..." for GET of streams
Request LyricsRequest(const Str& title, const Str& artist,
                      const Str& album, int secs);   // LRCLIB exact lookup
Request LyricsSearchRequest(const Str& title, const Str& artist);
// account (cookie needed in Session)
bool SignedIn(const Session& s);
Request AccountRequest(const Session& s);
Request LibraryRequest(const Session& s, const Str& browseId);
Request RateRequest(const Session& s, const Str& videoId, const Str& rating); // like|dislike|none
Request PlaylistAddRequest(const Session& s, const Str& plid, const Str& videoId);
Request PlaylistCreateRequest(const Session& s, const Str& title, const Str& videoId);

// ---- player clients
const Vec<Client>& DefaultClients();                  // VISIONOS(hls), IOS_PRODUCER, ANDROID_VR
Str ClientsJson();                                    // default clients.json text
bool LoadClients(const Str& text, Vec<Client>& out);  // false: unusable
// URI of the audio rendition in GROUP-ID `group` of an HLS master playlist (track: audio content id or "")
bool HlsAudioPlaylist(const Str& master, const Str& group,
                      const Str& track, Str& uri);

// ---- parsers (false = body is not valid JSON, or refused)
bool ParseSearch(const Str& body, Vec<Item>& items, Str& cont);
bool ParseFeed(const Str& body, Vec<Shelf>& shelves, Str& cont);
bool ParseHome(const Str& body, Home& out);
bool ParseSuggest(const Str& body, Vec<Str>& out);
bool ParseNext(const Str& body, Vec<Item>& items);
bool ParseNextFull(const Str& body, NextInfo& out);
bool ParseBrowse(const Str& body, Page& out);
bool ParseBrowseMore(const Str& body, Vec<Item>& items, Str& cont, bool& isNew);
bool ParsePlayer(const Str& body, PlayerInfo& out);
bool ParseLyrics(const Str& body, Lyrics& out);       // false: none / invalid
bool ParseAccount(const Str& body, Account& out);     // false: not signed in
bool ParseLibrary(const Str& body, Vec<Shelf>& shelves, Str& cont);
bool ParseOk(const Str& body);                        // valid JSON
bool ParsePlaylistEdit(const Str& body);              // status contains SUCCEEDED
bool ParsePlaylistCreate(const Str& body, Str& playlistId);

} // namespace yt

#endif
