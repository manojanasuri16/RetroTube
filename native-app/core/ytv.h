// RetroTube core: YouTube (video) request builders + response parsers.
// Portable C++98, no I/O, no exceptions, namespace yt. Same rules as ytm.h / json.h:
// yt::Str / yt::Vec (YT_OWN_CONTAINERS on Symbian), UTF-8 everywhere, parsers return false only
// when the body is not valid JSON.
//
// Reuses from ytm.h: Request, Session, Client, DefaultClients(), Sha1Hex(), SapisidOf(),
// UrlEncode(), DurSeconds(). In RetroTube, Session.version is the WEB client version
// (INNERTUBE_CLIENT_VERSION from www.youtube.com), not WEB_REMIX's.
//
// Parsers are built from real answers saved by tools/yt_formats_probe.py --fixtures
// (tests/data/fixtures). They walk the answer instead of fixed paths where YouTube moves
// things around (lockupViewModel / videoRenderer / richItemRenderer all give items).
// Shorts and ads are always skipped.
#ifndef YT_YTV_H
#define YT_YTV_H
#include "ytstr.h"
#include "json.h"
#include "ytm.h"

namespace yt {

enum VKind { VKOther, VKVideo, VKPlaylist, VKChannel };

struct VItem {
    VKind kind;
    Str id;          // videoId, playlistId or channelId
    Str title;
    Str channel;     // channel name ("" when the list is one channel's own)
    Str channelId;   // UC... or ""
    Str meta;        // "543K views · 3 years ago" / "1.2M subscribers" ...
    Str badge;       // "15:08", "11 videos", "LIVE" or ""
    Str thumb;       // JPEG URL (video: i.ytimg.com/vi/<id>/hqdefault.jpg, 480x360 4:3)
    Str avatar;      // channel picture URL (yt3.ggpht.com ...) or ""
    bool live;
    bool upcoming;   // a premiere or stream that has not started (not playable yet)
    int durSecs;     // DurSeconds(badge) for videos, else 0
    VItem() : kind(VKOther), live(false), upcoming(false), durSecs(0) {}
};

struct VFeed {
    Vec<VItem> items;
    Str cont;        // continuation token for the next page, "" at the end
};

struct VWatch {
    Str id, title, views, date, channel, channelId, channelThumb, subs, likes, description;
    Str shortViews, age;  // "23M views", "12 years ago" (the watch page's short forms)
    int likeStatus;  // 1 liked, -1 disliked, 0 neither / unknown (signed in only)
    int subscribed;  // 1 subscribed, 0 not, -1 unknown (no subscribe button)
    Vec<VItem> related;
    Str relatedCont;
    Str commentsCont;  // token for the first comments page ("" = comments off)
    VWatch() : likeStatus(0), subscribed(-1) {}
};

struct VComment {
    Str id, author, authorId, text, published, likes, replies;
    bool byCreator;
    VComment() : byCreator(false) {}
};

struct VComments {
    Str count;       // "5,271" or ""
    Vec<VComment> items;
    Str cont;
};

struct VChannel {
    Str id, title, handle, subs, videoCount, avatar, description;
    VFeed videos;    // items of the selected tab (Videos when fetched with ChannelVideosRequest)
};

struct VPlaylist {
    Str id, title, owner, ownerId, meta;
    VFeed items;
};

struct VFormat {
    int itag;
    Str url, mime, codecs, quality;
    int width, height, fps;
    long bitrate, length;     // bits/s, bytes (contentLength, 0 = unknown)
    long durationMs;
    bool cipher;              // signatureCipher only (no plain URL): unusable here
    bool audioDefault;        // audioTrack.audioIsDefault, or no audio track info
    VFormat() : itag(0), width(0), height(0), fps(0), bitrate(0), length(0), durationMs(0),
                cipher(false), audioDefault(true) {}
    bool isVideo() const;     // video/... mime
    bool isAvc() const;       // H.264 (avc1)
    bool isAac() const;       // audio/mp4 mp4a
    bool muxed() const;       // video and audio in one stream (formats[], e.g. itag 18)
};

struct VPlayer {
    Str status, reason, videoId, title, author, hls;
    long lengthSecs, expires;
    bool live;
    Vec<VFormat> formats;     // formats[] then adaptiveFormats[]
    VPlayer() : lengthSecs(0), expires(0), live(false) {}
};

// ---- requests (www.youtube.com/youtubei/v1, WEB client; signed in when s.cookie is set)
Request VSessionRequest();                                    // GET www.youtube.com
void ParseVSession(const Str& html, Str& visitor, Str& version);
// filter: "" (all), "videos", "channels", "playlists", "today", "week", "short" (<4 min),
// "long" (>20 min), "new" (sort by upload date)
Request VSearchRequest(const Session& s, const Str& query, const Str& filter = "");
Request VMoreRequest(const Session& s, const char* endpoint, const Str& token);  // "search" | "browse" | "next"
Request VSuggestRequest(const Str& text);                     // GET, JSONP answer
Request VBrowseRequest(const Session& s, const Str& browseId, const Str& params = "");
Request VChannelVideosRequest(const Session& s, const Str& channelId);
Request VPlaylistRequest(const Session& s, const Str& playlistId);
Request VNextRequest(const Session& s, const Str& videoId, const Str& playlistId = "");
Request VPlayerRequest(const Session& s, const Client& c, const Str& videoId);
// signed in
Request VHomeRequest(const Session& s);           // FEwhat_to_watch
Request VSubscriptionsRequest(const Session& s);  // FEsubscriptions
Request VHistoryRequest(const Session& s);        // FEhistory (YouTube's own watch history)
Request VWatchLaterRequest(const Session& s);     // VLWL
Request VLikedRequest(const Session& s);          // VLLL
Request VLikeRequest(const Session& s, const Str& videoId, int rating);  // 1 like, -1 dislike, 0 remove
Request VSubscribeRequest(const Session& s, const Str& channelId, bool on);  // subscribe / unsubscribe

// ---- parsers
bool ParseVFeed(const Str& body, VFeed& out);          // search, browse, any continuation
bool ParseVSuggest(const Str& body, Vec<Str>& out);
bool ParseVWatch(const Str& body, VWatch& out);        // next (watch page)
bool ParseVComments(const Str& body, VComments& out);  // next continuation (comments)
bool ParseVChannel(const Str& body, VChannel& out);
bool ParseVPlaylist(const Str& body, VPlaylist& out);
bool ParseVPlayer(const Str& body, VPlayer& out);

// ---- stream choice
// Best H.264 video at or below maxHeight (fps <= maxFps preferred) plus AAC (140, else 139).
// false when there is no usable pair; then try the next client or HLS.
bool PickStreams(const VPlayer& p, int maxHeight, int maxFps, VFormat& video, VFormat& audio);
// distinct heights of usable H.264 video streams, ascending (for the quality picker)
void Qualities(const VPlayer& p, Vec<int>& heights);

// ---- helpers (exposed for tests)
Str VText(const Json& t);   // simpleText / runs / content / plain string -> UTF-8
Str VideoThumb(const Str& videoId);   // https://i.ytimg.com/vi/<id>/hqdefault.jpg

} // namespace yt
#endif
