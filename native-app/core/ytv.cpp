// RetroTube core: YouTube (video) request builders + response parsers. See ytv.h.
#include "ytv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace yt {

static const char* kApi = "https://www.youtube.com/youtubei/v1/";
static const char* kOrigin = "https://www.youtube.com";
static const char* kUa = "Mozilla/5.0 (X11; Linux x86_64; rv:128.0) Gecko/20100101 Firefox/128.0";
static const char* kWebVersion = "2.20261210.10.00";   // seen 2026-12-14; the session page overrides it
static const char* kDot = " \xC2\xB7 ";                 // " · "

// Player field mask: the same fields the PC probe used successfully on 2026-12-14
// (yt_formats_probe.py MASK, without serverAbrStreamingUrl, plus author).
#define YTV_FMT "itag,url,signatureCipher,mimeType,width,height,fps,bitrate,averageBitrate," \
    "contentLength,approxDurationMs,qualityLabel,audioSampleRate,audioChannels,xtags," \
    "audioTrack(id,audioIsDefault)"
static const char* kPlayerMask =
    "playabilityStatus(status,reason),videoDetails(videoId,title,author,lengthSeconds,isLive),"
    "streamingData(expiresInSeconds,hlsManifestUrl,formats(" YTV_FMT "),adaptiveFormats(" YTV_FMT "))";

// ------------------------------------------------------------------ small helpers
static Str Int(long v) {
    char b[24];
    sprintf(b, "%ld", v);
    return b;
}
static Str Q(const Str& s) { return JsonQuote(s); }
static void AddHdr(Str& h, const Str& k, const Str& v) {
    if (!h.empty()) h += "\r\n";
    h += k; h += ": "; h += v;
}
static bool StartsWith(const Str& s, const char* p) {
    size_t n = strlen(p);
    return s.size() >= n && memcmp(s.data(), p, n) == 0;
}
static bool Contains(const Str& s, const char* p) { return s.find(p) != Str::npos; }
static Str Join(const Str& a, const Str& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return a + kDot + b;
}
static long NumOf(const Json& j) {
    if (j.isNum()) return (long)j.num();
    if (j.isStr()) return atol(j.str().c_str());
    return 0;
}
static Str PercentDecode(const Str& s) {
    Str o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size()) {
            char h[3] = { s[i + 1], s[i + 2], 0 };
            o += (char)strtol(h, 0, 16);
            i += 2;
        } else o += s[i];
    }
    return o;
}

Str VText(const Json& t) {
    if (t.isStr()) return t.str();
    if (!t.isObj()) return "";
    if (t.get("simpleText").isStr()) return t.get("simpleText").str();
    const Json& runs = t.get("runs");
    if (runs.isArr()) {
        Str s;
        for (size_t i = 0; i < runs.size(); i++) s += runs.at(i).get("text").str();
        return s;
    }
    if (t.get("content").isStr()) return t.get("content").str();
    return "";
}

Str VideoThumb(const Str& id) { return "https://i.ytimg.com/vi/" + id + "/hqdefault.jpg"; }

// First node under key `key` anywhere below n (depth first), or 0.
static const Json* FindKey(const Json& n, const char* key, int depth = 0) {
    if (depth > 64) return 0;
    if (n.isObj()) {
        if (n.has(key)) return &n.get(key);
        for (size_t i = 0; i < n.size(); i++) {
            const Json* r = FindKey(n.at(i), key, depth + 1);
            if (r) return r;
        }
    } else if (n.isArr()) {
        for (size_t i = 0; i < n.size(); i++) {
            const Json* r = FindKey(n.at(i), key, depth + 1);
            if (r) return r;
        }
    }
    return 0;
}

// First "browseId" that is a channel id (UC...), or "".
static Str FindChannelId(const Json& n, int depth = 0) {
    if (depth > 64) return "";
    if (n.isObj()) {
        const Json& b = n.get("browseId");
        if (b.isStr() && StartsWith(b.str(), "UC")) return b.str();
    }
    if (n.isObj() || n.isArr()) {
        for (size_t i = 0; i < n.size(); i++) {
            Str r = FindChannelId(n.at(i), depth + 1);
            if (!r.empty()) return r;
        }
    }
    return "";
}

// token of the first continuationCommand that has one (continuationItemViewModel nests one
// continuationCommand inside another), else the first "token" string.
static Str CmdToken(const Json& n, int depth) {
    if (depth > 64) return "";
    if (n.isObj()) {
        const Json& c = n.get("continuationCommand");
        if (c.get("token").isStr()) return c.get("token").str();
    }
    if (n.isObj() || n.isArr())
        for (size_t i = 0; i < n.size(); i++) {
            Str t = CmdToken(n.at(i), depth + 1);
            if (!t.empty()) return t;
        }
    return "";
}
static Str TokenOf(const Json& n) {
    Str t = CmdToken(n, 0);
    if (!t.empty()) return t;
    const Json* k = FindKey(n, "token");
    return k && k->isStr() ? k->str() : Str();
}

static Str FirstSourceUrl(const Json& n) {
    const Json* s = FindKey(n, "sources");
    if (s && s->isArr() && s->size()) return s->at(0).get("url").str();
    const Json* t = FindKey(n, "thumbnails");
    if (t && t->isArr() && t->size()) return t->at(0).get("url").str();
    return "";
}

static Str FullUrl(Str u) {
    if (StartsWith(u, "//")) u = "https:" + u;
    return u;
}

static Str LastThumbUrl(const Json& thumbs) {   // thumbnails[] or {thumbnails:[]}
    const Json& a = thumbs.isArr() ? thumbs : thumbs.get("thumbnails");
    if (!a.isArr() || !a.size()) return "";
    Str u = a.at(a.size() - 1).get("url").str();
    if (StartsWith(u, "//")) u = "https:" + u;
    return u;
}

// i.ytimg.com/vi/<id>/... -> <id>
static Str VideoIdOfThumb(const Str& url) {
    size_t p = url.find("/vi/");
    if (p == Str::npos) return "";
    p += 4;
    size_t e = url.find('/', p);
    return e == Str::npos ? Str() : url.substr(p, e - p);
}

// ------------------------------------------------------------------ requests
static Request WebRequest(const Session& s, const char* endpoint, const Str& inner) {
    Request r;
    Str ver = s.version.empty() ? Str(kWebVersion) : s.version;
    Str client = "{\"clientName\":\"WEB\",\"clientVersion\":" + Q(ver) + ",\"hl\":\"en\",\"gl\":\"US\"";
    AddHdr(r.headers, "Content-Type", "application/json");
    AddHdr(r.headers, "User-Agent", kUa);
    AddHdr(r.headers, "Origin", kOrigin);
    AddHdr(r.headers, "X-YouTube-Client-Name", "1");
    AddHdr(r.headers, "X-YouTube-Client-Version", ver);
    if (!s.visitor.empty()) {
        client += ",\"visitorData\":" + Q(s.visitor);
        AddHdr(r.headers, "X-Goog-Visitor-Id", s.visitor);
    }
    if (!s.cookie.empty()) {
        Str sid = SapisidOf(s.cookie);
        if (!sid.empty()) {
            long ts = s.now ? s.now : (long)time(0);
            Str msg = Int(ts) + " " + sid + " " + kOrigin;
            AddHdr(r.headers, "Referer", Str(kOrigin) + "/");
            AddHdr(r.headers, "Cookie", s.cookie + "; SOCS=CAI");
            AddHdr(r.headers, "Authorization", "SAPISIDHASH " + Int(ts) + "_" + Sha1Hex(msg));
            AddHdr(r.headers, "X-Goog-AuthUser", "0");
            AddHdr(r.headers, "X-Origin", kOrigin);
        }
    }
    client += "}";
    r.body = "{" + inner + (inner.empty() ? "" : ",") + "\"context\":{\"client\":" + client + "}}";
    r.url = Str(kApi) + endpoint + "?prettyPrint=false";
    return r;
}

Request VSessionRequest() {
    Request r;
    r.url = "https://www.youtube.com/";
    AddHdr(r.headers, "User-Agent", kUa);
    AddHdr(r.headers, "Cookie", "SOCS=CAI");
    return r;
}

static Str QuotedAfter(const Str& html, const char* key) {
    size_t p = html.find(key);
    if (p == Str::npos) return "";
    p += strlen(key);
    size_t e = html.find('"', p);
    return e == Str::npos ? Str() : html.substr(p, e - p);
}

void ParseVSession(const Str& html, Str& visitor, Str& version) {
    Str v = QuotedAfter(html, "\"VISITOR_DATA\":\"");
    if (!v.empty()) visitor = PercentDecode(v);
    Str c = QuotedAfter(html, "\"INNERTUBE_CLIENT_VERSION\":\"");
    if (!c.empty()) version = c;
}

static const char* SearchParams(const Str& f) {
    // protobuf search filters as the web client sends them. Only "playlists" is checked live
    // (2026-12-14 fixtures); the others are the web client's well-known values, unverified.
    if (f == "videos") return "EgIQAQ%3D%3D";
    if (f == "channels") return "EgIQAg%3D%3D";
    if (f == "playlists") return "EgIQAw%3D%3D";
    if (f == "today") return "EgIIAg%3D%3D";
    if (f == "week") return "EgIIAw%3D%3D";
    if (f == "short") return "EgIYAQ%3D%3D";
    if (f == "long") return "EgIYAg%3D%3D";
    if (f == "new") return "CAI%3D";
    return 0;
}

Request VSearchRequest(const Session& s, const Str& query, const Str& filter) {
    Str inner = "\"query\":" + Q(query);
    const char* p = SearchParams(filter);
    if (p) inner += ",\"params\":" + Q(p);
    return WebRequest(s, "search", inner);
}

Request VMoreRequest(const Session& s, const char* endpoint, const Str& token) {
    return WebRequest(s, endpoint, "\"continuation\":" + Q(token));
}

Request VSuggestRequest(const Str& text) {
    Request r;
    r.url = "https://suggestqueries-clients6.youtube.com/complete/search?client=youtube&ds=yt&hl=en&q=" +
            UrlEncode(text);
    AddHdr(r.headers, "User-Agent", kUa);
    return r;
}

Request VBrowseRequest(const Session& s, const Str& browseId, const Str& params) {
    Str inner = "\"browseId\":" + Q(browseId);
    if (!params.empty()) inner += ",\"params\":" + Q(params);
    return WebRequest(s, "browse", inner);
}

Request VChannelVideosRequest(const Session& s, const Str& channelId) {
    return VBrowseRequest(s, channelId, "EgZ2aWRlb3PyBgQKAjoA");   // Videos tab, checked 2026-12-14
}

Request VPlaylistRequest(const Session& s, const Str& playlistId) {
    return VBrowseRequest(s, StartsWith(playlistId, "VL") ? playlistId : "VL" + playlistId);
}

Request VNextRequest(const Session& s, const Str& videoId, const Str& playlistId) {
    Str inner = "\"videoId\":" + Q(videoId);
    if (!playlistId.empty()) inner += ",\"playlistId\":" + Q(playlistId);
    return WebRequest(s, "next", inner);
}

Request VPlayerRequest(const Session& s, const Client& c, const Str& videoId) {
    // Same client context as RetroYTM's PlayerRequest; never signed in (the player clients
    // work signed out and the cookie must not go to them).
    Request r;
    Str ctx = "{\"clientName\":" + Q(c.name) + ",\"clientVersion\":" + Q(c.version) +
              ",\"userAgent\":" + Q(c.ua) + ",\"hl\":\"en\",\"gl\":\"US\",\"deviceMake\":" +
              Q(c.make.empty() ? Str("Apple") : c.make) + ",\"deviceModel\":" + Q(c.model) +
              ",\"osName\":" + Q(c.os) + ",\"osVersion\":" + Q(c.osVersion);
    if (!s.visitor.empty()) ctx += ",\"visitorData\":" + Q(s.visitor);
    if (c.sdk) ctx += ",\"androidSdkVersion\":" + Int(c.sdk);
    ctx += "}";
    r.body = "{\"context\":{\"client\":" + ctx + "},\"videoId\":" + Q(videoId) +
             ",\"contentCheckOk\":true,\"racyCheckOk\":true}";
    AddHdr(r.headers, "Content-Type", "application/json");
    AddHdr(r.headers, "User-Agent", c.ua);
    AddHdr(r.headers, "X-YouTube-Client-Name", c.id);
    AddHdr(r.headers, "X-YouTube-Client-Version", c.version);
    AddHdr(r.headers, "Origin", kOrigin);
    AddHdr(r.headers, "X-Goog-FieldMask", kPlayerMask);
    if (!s.visitor.empty()) AddHdr(r.headers, "X-Goog-Visitor-Id", s.visitor);
    r.url = Str(kApi) + "player?prettyPrint=false";
    return r;
}

Request VHomeRequest(const Session& s) { return VBrowseRequest(s, "FEwhat_to_watch"); }
Request VSubscriptionsRequest(const Session& s) { return VBrowseRequest(s, "FEsubscriptions"); }
Request VHistoryRequest(const Session& s) { return VBrowseRequest(s, "FEhistory"); }
Request VWatchLaterRequest(const Session& s) { return VBrowseRequest(s, "VLWL"); }
Request VLikedRequest(const Session& s) { return VBrowseRequest(s, "VLLL"); }

Request VLikeRequest(const Session& s, const Str& videoId, int rating) {
    const char* ep = rating > 0 ? "like/like" : rating < 0 ? "like/dislike" : "like/removelike";
    return WebRequest(s, ep, "\"target\":{\"videoId\":" + Q(videoId) + "}");
}

Request VSubscribeRequest(const Session& s, const Str& channelId, bool on) {
    return WebRequest(s, on ? "subscription/subscribe" : "subscription/unsubscribe",
                      "\"channelIds\":[" + Q(channelId) + "],\"params\":\"" + (on ? "EgIIAhgA" : "CgIIAhgA") + "\"");
}

// ------------------------------------------------------------------ item parsing
static bool IsLiveStyle(const Str& style) { return Contains(style, "LIVE"); }

static void AddVideoRenderer(const Json& v, VFeed& f) {
    if (!v.get("videoId").isStr()) return;
    if (FindKey(v.get("navigationEndpoint"), "reelWatchEndpoint")) return;   // a Short
    VItem it;
    it.kind = VKVideo;
    it.id = v.get("videoId").str();
    it.title = VText(v.get("title"));
    const Json* by = &v.get("ownerText");
    if (!by->truthy()) by = &v.get("longBylineText");
    if (!by->truthy()) by = &v.get("shortBylineText");
    it.channel = VText(*by);
    it.channelId = FindChannelId(*by);
    Str views = VText(v.get("shortViewCountText"));
    if (views.empty()) views = VText(v.get("viewCountText"));
    it.meta = Join(views, VText(v.get("publishedTimeText")));
    if (it.meta.empty()) it.meta = VText(v.get("videoInfo"));   // playlistVideoRenderer
    it.badge = VText(v.get("lengthText"));
    const Json& badges = v.get("badges");
    for (size_t i = 0; i < badges.size(); i++)
        if (IsLiveStyle(badges.at(i).get("metadataBadgeRenderer").get("style").str())) it.live = true;
    if (it.live) it.badge = "LIVE";
    if (v.has("upcomingEventData")) { it.upcoming = true; it.badge = "Upcoming"; }
    it.durSecs = DurSeconds(it.badge);
    it.thumb = VideoThumb(it.id);
    it.avatar = FullUrl(FirstSourceUrl(v.get("channelThumbnailSupportedRenderers")));
    if (it.avatar.empty()) it.avatar = FullUrl(FirstSourceUrl(v.get("channelThumbnail")));
    f.items.push_back(it);
}

static Str PartText(const Json& part) {
    Str t = VText(part.get("text"));
    // related lockups say "12M" with "12 million views" as the spoken label
    Str a = part.get("accessibilityLabel").str();
    if (!t.empty() && !Contains(t, "view") && a.size() > 6 && a.substr(a.size() - 6) == " views")
        t += " views";
    return t;
}

static void AddLockup(const Json& l, VFeed& f) {
    Str type = l.get("contentType").str();
    VItem it;
    if (type == "LOCKUP_CONTENT_TYPE_VIDEO") it.kind = VKVideo;
    else if (Contains(type, "PLAYLIST") || Contains(type, "PODCAST") || Contains(type, "COURSE") ||
             Contains(type, "ALBUM")) it.kind = VKPlaylist;
    else if (Contains(type, "CHANNEL")) it.kind = VKChannel;
    else return;                                          // Shorts and anything unknown
    it.id = l.get("contentId").str();
    if (it.id.empty()) return;
    const Json& lm = l.get("metadata").get("lockupMetadataViewModel");
    it.title = VText(lm.get("title"));
    const Json& rows = lm.get("metadata").get("contentMetadataViewModel").get("metadataRows");
    Vec<const Json*> used;
    for (size_t i = 0; i < rows.size(); i++) {
        const Json& r = rows.at(i);
        if (r.has("isSpacerRow")) break;                   // playlist previews follow
        if (!r.get("metadataParts").size()) continue;       // badge rows
        used.push_back(&r);
    }
    for (size_t i = 0; i < used.size(); i++) {
        const Json& parts = used[i]->get("metadataParts");
        // first row is the channel when more rows follow, when it links to a channel, or
        // (history) when it has two parts and the lockup has a channel avatar
        bool chanRow = i == 0 && (used.size() >= 2 || !FindChannelId(parts).empty() ||
                                  (parts.size() >= 2 && !FindChannelId(l.get("metadata")).empty()));
        size_t k = 0;
        if (chanRow) it.channel = PartText(parts.at(k++));
        for (; k < parts.size(); k++) {
            Str t = PartText(parts.at(k));
            if (chanRow && t == "Playlist") continue;          // the kind, shown by the icon
            it.meta = Join(it.meta, t);
        }
    }
    it.channelId = FindChannelId(l.get("metadata"));
    if (it.kind == VKChannel) it.channelId = it.id;
    // thumbnail badge: duration, "11 videos" or live
    const Json& img = l.get("contentImage");
    const Json* b = FindKey(img, "thumbnailBadgeViewModel");
    if (b) {
        it.badge = b->get("text").str();
        if (IsLiveStyle(b->get("badgeStyle").str())) { it.live = true; it.badge = "LIVE"; }
    }
    if (it.badge == "Upcoming" || StartsWith(it.meta, "Premieres") || Contains(it.meta, "Scheduled for"))
        it.upcoming = true;
    if (it.kind == VKVideo) {
        it.durSecs = DurSeconds(it.badge);
        it.thumb = VideoThumb(it.id);
    } else {
        Str u = FirstSourceUrl(img);
        Str vid = VideoIdOfThumb(u);
        it.thumb = vid.empty() ? u : VideoThumb(vid);
        if (StartsWith(it.thumb, "//")) it.thumb = "https:" + it.thumb;
    }
    if (it.kind == VKChannel) it.avatar = it.thumb;
    else it.avatar = FullUrl(FirstSourceUrl(lm.get("image")));
    f.items.push_back(it);
}

static void AddChannelRenderer(const Json& c, VFeed& f) {
    VItem it;
    it.kind = VKChannel;
    it.id = c.get("channelId").str();
    if (it.id.empty()) return;
    it.channelId = it.id;
    it.title = VText(c.get("title"));
    // the web client shows the handle in subscriberCountText and the subscribers in videoCountText
    it.meta = Join(VText(c.get("videoCountText")), VText(c.get("subscriberCountText")));
    it.thumb = LastThumbUrl(c.get("thumbnail"));
    it.avatar = it.thumb;
    f.items.push_back(it);
}

static bool SkipKey(const char* k) {
    static const char* const skip[] = {
        "adSlotRenderer", "gridShelfViewModel", "reelShelfRenderer", "shortsLockupViewModel",
        "reelItemRenderer", "richSectionRenderer", "frameworkUpdates", "topbar", "header",
        "responseContext", "commentRepliesRenderer", "promotedSparklesWebRenderer",
        "searchPyvRenderer", "microformat", "sidebar", "menu", "menuRenderer", 0 };
    for (int i = 0; skip[i]; i++) if (!strcmp(k, skip[i])) return true;
    return false;
}

static void Collect(const Json& n, VFeed& f, int depth) {
    if (depth > 64) return;
    if (n.isArr()) {
        for (size_t i = 0; i < n.size(); i++) Collect(n.at(i), f, depth + 1);
        return;
    }
    if (!n.isObj()) return;
    for (size_t i = 0; i < n.size(); i++) {
        const char* k = n.key(i);
        const Json& v = n.at(i);
        if (SkipKey(k)) continue;
        if (!strcmp(k, "videoRenderer") || !strcmp(k, "compactVideoRenderer") ||
            !strcmp(k, "gridVideoRenderer") || !strcmp(k, "playlistVideoRenderer"))
            AddVideoRenderer(v, f);
        else if (!strcmp(k, "lockupViewModel")) AddLockup(v, f);
        else if (!strcmp(k, "channelRenderer") || !strcmp(k, "gridChannelRenderer"))
            AddChannelRenderer(v, f);
        else if (!strcmp(k, "continuationItemRenderer") || !strcmp(k, "continuationItemViewModel")) {
            Str t = TokenOf(v);
            if (!t.empty()) f.cont = t;
        } else Collect(v, f, depth + 1);
    }
}

bool ParseVFeed(const Str& body, VFeed& out) {
    Json j;
    if (!Json::parse(body, j)) return false;
    Collect(j, out, 0);
    return true;
}

bool ParseVSuggest(const Str& body, Vec<Str>& out) {
    size_t a = body.find('('), b = body.size();
    while (b > 0 && body[b - 1] != ')') b--;
    if (a == Str::npos || b <= a + 1) return false;
    Json j;
    if (!Json::parse(body.substr(a + 1, b - 1 - (a + 1)), j) || !j.isArr()) return false;
    const Json& list = j.at(1);
    for (size_t i = 0; i < list.size(); i++) {
        const Json& e = list.at(i);
        Str s = e.isArr() ? e.at(0).str() : e.str();
        if (!s.empty()) out.push_back(s);
    }
    return true;
}

// ------------------------------------------------------------------ watch page
bool ParseVWatch(const Str& body, VWatch& out) {
    Json j;
    if (!Json::parse(body, j)) return false;
    out.id = j.get("currentVideoEndpoint").get("watchEndpoint").get("videoId").str();
    const Json& two = j.get("contents").get("twoColumnWatchNextResults");
    const Json& main = two.get("results").get("results").get("contents");
    for (size_t i = 0; i < main.size(); i++) {
        const Json& c = main.at(i);
        if (c.has("videoPrimaryInfoRenderer")) {
            const Json& p = c.get("videoPrimaryInfoRenderer");
            out.title = VText(p.get("title"));
            out.views = VText(p.get("viewCount").get("videoViewCountRenderer").get("viewCount"));
            out.date = VText(p.get("dateText"));
            out.shortViews = VText(p.get("viewCount").get("videoViewCountRenderer").get("shortViewCount"));
            out.age = VText(p.get("relativeDateText"));
            const Json* like = FindKey(p.get("videoActions"), "likeButtonViewModel");
            if (like) {
                const Json* bvm = FindKey(*like, "buttonViewModel");
                if (bvm) out.likes = bvm->get("title").str();
                const Json* st = FindKey(*like, "likeStatus");
                if (st && st->isStr()) {
                    if (st->str() == "LIKE") out.likeStatus = 1;
                    else if (st->str() == "DISLIKE") out.likeStatus = -1;
                }
            }
        } else if (c.has("videoSecondaryInfoRenderer")) {
            const Json& s = c.get("videoSecondaryInfoRenderer");
            const Json& o = s.get("owner").get("videoOwnerRenderer");
            out.channel = VText(o.get("title"));
            out.channelId = FindChannelId(o.get("title"));
            if (out.channelId.empty()) out.channelId = FindChannelId(o);
            out.subs = VText(o.get("subscriberCountText"));
            out.channelThumb = LastThumbUrl(o.get("thumbnail"));
            const Json* sub = FindKey(s.get("subscribeButton"), "subscribed");
            if (sub && sub->isBool()) out.subscribed = sub->b() ? 1 : 0;
            out.description = VText(s.get("attributedDescription"));
            if (out.description.empty()) out.description = VText(s.get("description"));
        } else if (c.has("itemSectionRenderer")) {
            const Json& is = c.get("itemSectionRenderer");
            const Json* cir = FindKey(is, "continuationItemRenderer");
            if (cir && (is.get("sectionIdentifier").str() == "comment-item-section" ||
                        out.commentsCont.empty()))
                out.commentsCont = TokenOf(*cir);
        }
    }
    VFeed rel;
    Collect(two.get("secondaryResults"), rel, 0);
    out.related = rel.items;
    out.relatedCont = rel.cont;
    return true;
}

// ------------------------------------------------------------------ comments
static void CollectComments(const Json& n, Vec<const Json*>& vms, Str& cont, int depth) {
    if (depth > 64) return;
    if (n.isArr()) {
        for (size_t i = 0; i < n.size(); i++) CollectComments(n.at(i), vms, cont, depth + 1);
        return;
    }
    if (!n.isObj()) return;
    for (size_t i = 0; i < n.size(); i++) {
        const char* k = n.key(i);
        const Json& v = n.at(i);
        if (!strcmp(k, "commentRepliesRenderer")) continue;    // replies load on their own
        if (!strcmp(k, "commentViewModel") && v.has("commentKey")) vms.push_back(&v);
        else if (!strcmp(k, "continuationItemRenderer")) {
            Str t = TokenOf(v);
            if (!t.empty()) cont = t;
        } else CollectComments(v, vms, cont, depth + 1);
    }
}

bool ParseVComments(const Str& body, VComments& out) {
    Json j;
    if (!Json::parse(body, j)) return false;
    const Json* hdr = FindKey(j, "commentsHeaderRenderer");
    if (hdr) {
        const Json& ct = hdr->get("countText");
        out.count = ct.get("runs").size() ? ct.get("runs").at(0).get("text").str() : VText(ct);
    }
    Vec<const Json*> vms;
    CollectComments(j.get("onResponseReceivedEndpoints"), vms, out.cont, 0);
    const Json& muts = j.get("frameworkUpdates").get("entityBatchUpdate").get("mutations");
    for (size_t i = 0; i < vms.size(); i++) {
        const Str& key = vms[i]->get("commentKey").str();
        for (size_t m = 0; m < muts.size(); m++) {
            const Json& p = muts.at(m).get("payload").get("commentEntityPayload");
            if (!p.isObj() || p.get("key").str() != key) continue;
            VComment c;
            const Json& pr = p.get("properties");
            const Json& au = p.get("author");
            const Json& tb = p.get("toolbar");
            c.id = pr.get("commentId").str();
            c.text = VText(pr.get("content"));
            c.published = pr.get("publishedTime").str();
            c.author = au.get("displayName").str();
            c.authorId = au.get("channelId").str();
            c.byCreator = au.get("isCreator").b();
            c.likes = tb.get("likeCountNotliked").str();
            c.replies = tb.get("replyCount").str();
            out.items.push_back(c);
            break;
        }
    }
    return true;
}

// ------------------------------------------------------------------ channel / playlist
static void HeaderParts(const Json& phvm, Vec<const Json*>& parts) {
    const Json& rows = phvm.get("metadata").get("contentMetadataViewModel").get("metadataRows");
    for (size_t i = 0; i < rows.size(); i++) {
        const Json& ps = rows.at(i).get("metadataParts");
        for (size_t k = 0; k < ps.size(); k++) parts.push_back(&ps.at(k));
    }
}

static const Json& SelectedTab(const Json& j) {
    const Json& tabs = j.get("contents").get("twoColumnBrowseResultsRenderer").get("tabs");
    for (size_t i = 0; i < tabs.size(); i++)
        if (tabs.at(i).get("tabRenderer").get("selected").b()) return tabs.at(i).get("tabRenderer").get("content");
    return j.get("contents");
}

bool ParseVChannel(const Str& body, VChannel& out) {
    Json j;
    if (!Json::parse(body, j)) return false;
    const Json& md = j.get("metadata").get("channelMetadataRenderer");
    out.id = md.get("externalId").str();
    out.title = md.get("title").str();
    out.description = md.get("description").str();
    const Json* ph = FindKey(j.get("header"), "pageHeaderViewModel");
    if (ph) {
        if (out.title.empty()) out.title = VText(ph->get("title").get("dynamicTextViewModel").get("text"));
        out.avatar = FirstSourceUrl(ph->get("image"));
        Vec<const Json*> parts;
        HeaderParts(*ph, parts);
        for (size_t i = 0; i < parts.size(); i++) {
            Str t = VText(parts[i]->get("text"));
            if (StartsWith(t, "@")) out.handle = t;
            else if (Contains(t, "subscriber")) out.subs = t;
            else if (Contains(t, "video")) out.videoCount = t;
        }
    }
    if (out.avatar.empty()) out.avatar = LastThumbUrl(md.get("avatar"));
    Collect(SelectedTab(j), out.videos, 0);
    return true;
}

bool ParseVPlaylist(const Str& body, VPlaylist& out) {
    Json j;
    if (!Json::parse(body, j)) return false;
    out.title = j.get("metadata").get("playlistMetadataRenderer").get("title").str();
    Str canon = j.get("microformat").get("microformatDataRenderer").get("urlCanonical").str();
    size_t p = canon.find("list=");
    if (p != Str::npos) {
        out.id = canon.substr(p + 5);
        size_t amp = out.id.find('&');
        if (amp != Str::npos) out.id = out.id.substr(0, amp);
    }
    const Json* ph = FindKey(j.get("header"), "pageHeaderViewModel");
    if (ph) {
        if (out.title.empty()) out.title = VText(ph->get("title").get("dynamicTextViewModel").get("text"));
        Vec<const Json*> parts;
        HeaderParts(*ph, parts);
        for (size_t i = 0; i < parts.size(); i++) {
            const Json* tj = FindKey(*parts[i], "text");
            Str t = tj ? VText(*tj) : Str();
            if (out.owner.empty() && StartsWith(t, "by ")) {
                out.owner = t.substr(3);
                out.ownerId = FindChannelId(*parts[i]);
            } else if (!t.empty()) out.meta = Join(out.meta, t);
        }
    }
    Collect(SelectedTab(j), out.items, 0);
    return true;
}

// ------------------------------------------------------------------ player
bool VFormat::isVideo() const { return StartsWith(mime, "video/"); }
bool VFormat::isAvc() const { return isVideo() && StartsWith(codecs, "avc1"); }
bool VFormat::isAac() const { return StartsWith(mime, "audio/mp4") && StartsWith(codecs, "mp4a"); }
bool VFormat::muxed() const { return isVideo() && Contains(codecs, "mp4a"); }

static void AddFormats(const Json& a, Vec<VFormat>& out) {
    for (size_t i = 0; i < a.size(); i++) {
        const Json& f = a.at(i);
        VFormat v;
        v.itag = f.get("itag").toInt();
        v.url = f.get("url").str();
        v.cipher = v.url.empty() && f.get("signatureCipher").truthy();
        v.mime = f.get("mimeType").str();
        size_t c = v.mime.find("codecs=\"");
        if (c != Str::npos) {
            size_t e = v.mime.find('"', c + 8);
            v.codecs = v.mime.substr(c + 8, e == Str::npos ? Str::npos : e - (c + 8));
        }
        v.quality = f.get("qualityLabel").str();
        v.width = (int)NumOf(f.get("width"));
        v.height = (int)NumOf(f.get("height"));
        v.fps = (int)NumOf(f.get("fps"));
        v.bitrate = NumOf(f.get("bitrate"));
        v.length = NumOf(f.get("contentLength"));
        v.durationMs = NumOf(f.get("approxDurationMs"));
        const Json& at = f.get("audioTrack");
        if (at.isObj()) v.audioDefault = at.get("audioIsDefault").b();
        out.push_back(v);
    }
}

bool ParseVPlayer(const Str& body, VPlayer& out) {
    Json j;
    if (!Json::parse(body, j) || !j.isObj()) return false;
    out.status = j.get("playabilityStatus").get("status").str();
    out.reason = j.get("playabilityStatus").get("reason").str();
    const Json& d = j.get("videoDetails");
    out.videoId = d.get("videoId").str();
    out.title = d.get("title").str();
    out.author = d.get("author").str();
    out.lengthSecs = NumOf(d.get("lengthSeconds"));
    out.live = d.get("isLive").b();
    const Json& sd = j.get("streamingData");
    out.expires = NumOf(sd.get("expiresInSeconds"));
    out.hls = sd.get("hlsManifestUrl").str();
    AddFormats(sd.get("formats"), out.formats);
    AddFormats(sd.get("adaptiveFormats"), out.formats);
    return true;
}

static bool UsableVideo(const VFormat& f) { return f.isAvc() && !f.muxed() && !f.url.empty() && f.height > 0; }

bool PickStreams(const VPlayer& p, int maxHeight, int maxFps, VFormat& video, VFormat& audio) {
    int best = -1, low = -1;
    for (size_t i = 0; i < p.formats.size(); i++) {
        const VFormat& f = p.formats[i];
        if (!UsableVideo(f)) continue;
        bool fpsOk = f.fps <= maxFps;
        if (f.height <= maxHeight) {
            if (best < 0) { best = (int)i; continue; }
            const VFormat& b = p.formats[best];
            bool bOk = b.fps <= maxFps;
            if (fpsOk != bOk) { if (fpsOk) best = (int)i; continue; }
            if (f.height != b.height) { if (f.height > b.height) best = (int)i; continue; }
            if (f.fps != b.fps) { if (f.fps < b.fps) best = (int)i; continue; }
            if (f.bitrate && f.bitrate < b.bitrate) best = (int)i;
        } else {
            if (low < 0) { low = (int)i; continue; }
            const VFormat& b = p.formats[low];
            bool bOk = b.fps <= maxFps;
            if (fpsOk != bOk) { if (fpsOk) low = (int)i; continue; }
            if (f.height < b.height) low = (int)i;
        }
    }
    if (best < 0) best = low;
    int aud = -1, audScore = -1;
    for (size_t i = 0; i < p.formats.size(); i++) {
        const VFormat& f = p.formats[i];
        if (!f.isAac() || f.url.empty()) continue;
        int s = (f.audioDefault ? 4 : 0) + (f.itag == 140 ? 2 : f.itag == 139 ? 1 : 0);
        if (s > audScore) { audScore = s; aud = (int)i; }
    }
    if (best < 0 || aud < 0) return false;
    video = p.formats[best];
    audio = p.formats[aud];
    return true;
}

void Qualities(const VPlayer& p, Vec<int>& heights) {
    heights.clear();
    for (size_t i = 0; i < p.formats.size(); i++) {
        const VFormat& f = p.formats[i];
        if (!UsableVideo(f)) continue;
        size_t k = 0;
        while (k < heights.size() && heights[k] < f.height) k++;
        if (k < heights.size() && heights[k] == f.height) continue;
        heights.push_back(0);
        for (size_t m = heights.size() - 1; m > k; m--) heights[m] = heights[m - 1];
        heights[k] = f.height;
    }
}

} // namespace yt
