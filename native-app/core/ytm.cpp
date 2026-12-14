#include "ytm.h"
#include "ytm_masks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace yt {

static const char* kMusic = "https://music.youtube.com/youtubei/v1/";
static const char* kWww = "https://www.youtube.com/youtubei/v1/";
static const char* kWebUa = "Mozilla/5.0 (X11; Linux x86_64; rv:128.0) Gecko/20100101 Firefox/128.0";
static const char* kSafariUa = "Mozilla/5.0 (Macintosh; Intel Mac OS X 15_7_3) AppleWebKit/605.1.15 "
                               "(KHTML, like Gecko) Version/26.0 Safari/605.1.15";
static const char* kLrclibUa = "RetroYTM (github.com/manojanasuri16/RetroYTM)";
static const char* kSep = " \xE2\x80\xA2 ";   // " . " with U+2022 bullet

static const char* const kTypeWords[] = { "Song", "Video", "Album", "Single", "EP", "Playlist",
                                          "Artist", "Episode", "Podcast", 0 };

const char* KindName(Kind k) {
    switch (k) {
    case KSong: return "song"; case KVideo: return "video"; case KAlbum: return "album";
    case KPlaylist: return "playlist"; case KArtist: return "artist"; case KMood: return "mood";
    case KChip: return "chip"; default: return "other";
    }
}

// ------------------------------------------------------------------ string helpers
static bool StartsWith(const Str& s, const char* p) {
    size_t n = strlen(p);
    return s.size() >= n && memcmp(s.data(), p, n) == 0;
}
static bool EndsWith(const Str& s, const char* p) {
    size_t n = strlen(p);
    return s.size() >= n && memcmp(s.data() + s.size() - n, p, n) == 0;
}
static bool Contains(const Str& s, const char* p) { return s.find(p) != Str::npos; }

static Str Strip(const Str& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    return s.substr(a, b - a);
}

static Vec<Str> Split(const Str& s, const Str& sep) {
    Vec<Str> out;
    size_t at = 0;
    for (;;) {
        size_t i = s.find(sep, at);
        if (i == Str::npos) { out.push_back(s.substr(at)); break; }
        out.push_back(s.substr(at, i - at));
        at = i + sep.size();
    }
    return out;
}

static Str Join(const Vec<Str>& v, const char* sep) {
    Str r;
    for (size_t i = 0; i < v.size(); i++) { if (i) r += sep; r += v[i]; }
    return r;
}

static Str Replace(const Str& s, const char* a, const char* b) {
    Str r;
    size_t n = strlen(a), at = 0;
    for (;;) {
        size_t i = s.find(a, at);
        if (i == Str::npos) { r += s.substr(at); break; }
        r += s.substr(at, i - at); r += b; at = i + n;
    }
    return r;
}

static Str Int(long v) {
    char b[32];
    sprintf(b, "%ld", v);
    return b;
}

static Str Q(const Str& s) { return JsonQuote(s); }

Str UrlEncode(const Str& s) {
    static const char* hexd = "0123456789ABCDEF";
    Str r;
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            c == '-' || c == '_' || c == '.' || c == '~') r += (char)c;
        else { r += '%'; r += hexd[c >> 4]; r += hexd[c & 15]; }
    }
    return r;
}

// "N" / "N:NN" / "N:NN:NN" with N one or two digits
static bool IsDur(const Str& s) {
    size_t i = 0, n = s.size();
    int groups = 0;
    for (;;) {
        size_t d = i;
        while (i < n && s[i] >= '0' && s[i] <= '9') i++;
        size_t len = i - d;
        if (groups == 0 ? (len < 1 || len > 2) : len != 2) return false;
        groups++;
        if (i == n) return groups >= 2 && groups <= 3;
        if (s[i] != ':' || groups >= 3) return false;
        i++;
    }
}

int DurSeconds(const Str& text) {
    int n = 0;
    Vec<Str> p = Split(text, ":");
    for (size_t i = 0; i < p.size(); i++) {
        if (p[i].empty()) return 0;
        for (size_t k = 0; k < p[i].size(); k++) if (p[i][k] < '0' || p[i][k] > '9') return 0;
        n = n * 60 + atoi(p[i].c_str());
    }
    return text.empty() ? 0 : n;
}

// ------------------------------------------------------------------ SHA1
Str Sha1Hex(const Str& data) {
    unsigned long h[5] = { 0x67452301UL, 0xEFCDAB89UL, 0x98BADCFEUL, 0x10325476UL, 0xC3D2E1F0UL };
    Str m = data;
    unsigned long bits = (unsigned long)data.size() * 8;
    m += (char)0x80;
    while (m.size() % 64 != 56) m += (char)0;
    for (int i = 7; i >= 0; i--) m += (char)(i >= 4 ? 0 : ((bits >> (i * 8)) & 0xFF));
    for (size_t off = 0; off < m.size(); off += 64) {
        unsigned long w[80];
        for (int i = 0; i < 16; i++)
            w[i] = ((unsigned long)(unsigned char)m[off + i * 4] << 24) |
                   ((unsigned long)(unsigned char)m[off + i * 4 + 1] << 16) |
                   ((unsigned long)(unsigned char)m[off + i * 4 + 2] << 8) |
                   (unsigned long)(unsigned char)m[off + i * 4 + 3];
        for (int i = 16; i < 80; i++) {
            unsigned long x = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
            w[i] = ((x << 1) | (x >> 31)) & 0xFFFFFFFFUL;
        }
        unsigned long a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            unsigned long f, k;
            if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5A827999UL; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1UL; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCUL; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6UL; }
            unsigned long t = ((((a << 5) | (a >> 27)) & 0xFFFFFFFFUL) + (f & 0xFFFFFFFFUL) + e + k + w[i]) & 0xFFFFFFFFUL;
            e = d; d = c; c = ((b << 30) | (b >> 2)) & 0xFFFFFFFFUL; b = a; a = t;
        }
        h[0] = (h[0] + a) & 0xFFFFFFFFUL; h[1] = (h[1] + b) & 0xFFFFFFFFUL;
        h[2] = (h[2] + c) & 0xFFFFFFFFUL; h[3] = (h[3] + d) & 0xFFFFFFFFUL;
        h[4] = (h[4] + e) & 0xFFFFFFFFUL;
    }
    char out[41];
    for (int i = 0; i < 5; i++) sprintf(out + i * 8, "%08lx", h[i]);
    return out;
}

Str SapisidOf(const Str& cookie) {
    static const char* const names[] = { "__Secure-3PAPISID", "SAPISID", 0 };
    Vec<Str> parts = Split(cookie, ";");
    for (int n = 0; names[n]; n++) {
        for (size_t i = 0; i < parts.size(); i++) {
            size_t eq = parts[i].find('=');
            if (eq == Str::npos) continue;
            if (Strip(parts[i].substr(0, eq)) == names[n]) {
                Str v = Strip(parts[i].substr(eq + 1));
                if (!v.empty()) return v;
            }
        }
    }
    return "";
}

// ------------------------------------------------------------------ request building
static void AddHdr(Str& h, const Str& k, const Str& v) {
    if (!h.empty()) h += "\r\n";
    h += k; h += ": "; h += v;
}

bool SignedIn(const Session& s) { return !s.cookie.empty(); }

static Request MusicRequest(const Session& s, const char* endpoint, const Str& inner,
                            const char* mask) {
    Request r;
    Str client = "{\"clientName\":\"WEB_REMIX\",\"clientVersion\":" +
                         Q(s.version.empty() ? "1.20251201.01.00" : s.version) +
                         ",\"hl\":\"en\",\"gl\":\"US\"";
    AddHdr(r.headers, "Content-Type", "application/json");
    AddHdr(r.headers, "User-Agent", kWebUa);
    AddHdr(r.headers, "Origin", "https://music.youtube.com");
    if (mask && *mask) AddHdr(r.headers, "X-Goog-FieldMask", mask);
    if (!s.visitor.empty()) {
        client += ",\"visitorData\":" + Q(s.visitor);
        AddHdr(r.headers, "X-Goog-Visitor-Id", s.visitor);
    }
    if (!s.cookie.empty()) {
        AddHdr(r.headers, "Referer", "https://music.youtube.com/");
        Str sid = SapisidOf(s.cookie);
        if (!sid.empty()) {
            long ts = s.now ? s.now : (long)time(0);
            Str origin = "https://music.youtube.com";
            Str msg = Int(ts) + " " + sid + " " + origin;
            AddHdr(r.headers, "Cookie", s.cookie + "; SOCS=CAI");
            AddHdr(r.headers, "Authorization", "SAPISIDHASH " + Int(ts) + "_" + Sha1Hex(msg));
            AddHdr(r.headers, "X-Goog-AuthUser", "0");
            AddHdr(r.headers, "X-Origin", origin);
        }
    }
    client += "}";
    r.body = "{" + inner + (inner.empty() ? "" : ",") + "\"context\":{\"client\":" + client + "}}";
    r.url = Str(kMusic) + endpoint + "?prettyPrint=false";
    return r;
}

static Request ContinuationRequest(const Session& s, const char* endpoint, const Str& token,
                                   const char* mask) {
    Request r = MusicRequest(s, endpoint, "", mask);
    r.url += "&ctoken=" + token + "&continuation=" + token + "&type=next";
    return r;
}

Request SessionRequest() {
    Request r;
    r.url = "https://music.youtube.com/";
    AddHdr(r.headers, "Cookie", "SOCS=CAI");
    AddHdr(r.headers, "User-Agent", kSafariUa);
    return r;
}

static Str Between(const Str& t, const char* a, const char* b) {
    size_t i = t.find(a);
    if (i == Str::npos) return "";
    i += strlen(a);
    size_t j = t.find(b, i);
    if (j == Str::npos) return "";
    return t.substr(i, j - i);
}

void ParseSession(const Str& html, Str& visitor, Str& version) {
    visitor = Replace(Between(html, "\"VISITOR_DATA\":\"", "\""), "%3D", "=");
    version = Between(html, "\"INNERTUBE_CLIENT_VERSION\":\"", "\"");
    if (visitor.size() > 2000 || visitor.find('\\') != Str::npos) visitor = "";
    if (version.size() > 40) version = "";
}

static const char* FilterParams(const Str& f) {
    if (f == "songs") return "EgWKAQIIAWoMEA4QChADEAQQCRAF";
    if (f == "videos") return "EgWKAQIQAWoMEA4QChADEAQQCRAF";
    if (f == "albums") return "EgWKAQIYAWoMEA4QChADEAQQCRAF";
    if (f == "artists") return "EgWKAQIgAWoMEA4QChADEAQQCRAF";
    if (f == "playlists") return "EgeKAQQoAEABagwQDhAKEAMQBBAJEAU%3D";
    return 0;
}

Request SearchRequest(const Session& s, const Str& query, const char* filter) {
    Str inner = "\"query\":" + Q(query);
    const char* p = filter ? FilterParams(filter) : 0;
    if (p) inner += Str(",\"params\":") + Q(p);
    return MusicRequest(s, "search", inner, YT_SEARCH);
}

Request SearchMoreRequest(const Session& s, const Str& token) {
    return ContinuationRequest(s, "search", token, YT_SEARCH);
}

Request BrowseRequest(const Session& s, const Str& id, const Str& params) {
    Str inner = "\"browseId\":" + Q(id);
    if (!params.empty()) inner += ",\"params\":" + Q(params);
    bool feed = id == "FEmusic_home" || id == "FEmusic_explore" || id == "FEmusic_charts" ||
                id == "FEmusic_moods_and_genres" || id == "FEmusic_new_releases";
    return MusicRequest(s, "browse", inner, feed ? YT_FEED : YT_BROWSE);
}

Request BrowseMoreRequest(const Session& s, const Str& token, bool isNew) {
    if (isNew) return MusicRequest(s, "browse", "\"continuation\":" + Q(token), YT_BROWSE_MORE);
    return ContinuationRequest(s, "browse", token, YT_BROWSE_MORE);
}

Request HomeRequest(const Session& s) { return BrowseRequest(s, "FEmusic_home", ""); }
Request ExploreRequest(const Session& s) { return BrowseRequest(s, "FEmusic_explore", ""); }
Request HomeMoreRequest(const Session& s, const Str& token) {
    return ContinuationRequest(s, "browse", token, YT_FEED);
}

Request NextRequest(const Session& s, const Str& videoId, const Str& playlistId) {
    Str inner = "\"isAudioOnly\":true,\"enablePersistentPlaylistPanel\":true,"
                        "\"tunerSettingValue\":\"AUTOMIX_SETTING_NORMAL\"";
    if (!videoId.empty()) inner += ",\"videoId\":" + Q(videoId);
    if (!playlistId.empty()) {
        Str p = StartsWith(playlistId, "VL") ? playlistId.substr(2) : playlistId;
        inner += ",\"playlistId\":" + Q(p);
    } else {
        inner += ",\"playlistId\":" + Q("RDAMVM" + videoId) + ",\"params\":\"wAEB\"";
    }
    return MusicRequest(s, "next", inner, YT_NEXT);
}

Request SuggestRequest(const Session& s, const Str& text) {
    return MusicRequest(s, "music/get_search_suggestions", "\"input\":" + Q(text), YT_SUGGEST);
}

// ---- player clients
const Vec<Client>& DefaultClients() {
    static Vec<Client>* v = 0;
    if (!v) {
        v = new Vec<Client>();
        Client c;
        c.name = "VISIONOS"; c.id = "101"; c.version = "1.02"; c.mode = "hls"; c.make = "Apple";
        c.model = "RealityDevice17,1"; c.os = "visionOS"; c.osVersion = "26.5.23O471"; c.ua = kSafariUa;
        v->push_back(c);
        Client d;
        d.name = "IOS_PRODUCER"; d.id = "92"; d.version = "0.147.945"; d.mode = "direct"; d.make = "Apple";
        d.model = "iPhone16,2"; d.os = "iPhone"; d.osVersion = "18.3.2.22D82";
        d.ua = "com.google.ios.youtubeproducer/0.147.945 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)";
        v->push_back(d);
        Client e;
        e.name = "ANDROID_VR"; e.id = "28"; e.version = "1.73.21"; e.mode = "direct"; e.make = "Pico";
        e.model = "A8110"; e.os = "Android"; e.osVersion = "10"; e.sdk = 29;
        e.ua = "com.google.android.apps.youtube.vr.pico/1.73.21 (Linux; U; Android 10; A8110 Build/QKQ1) gzip";
        v->push_back(e);
    }
    return *v;
}

Str ClientsJson() {
    const Vec<Client>& cs = DefaultClients();
    Str r = "{\"version\":1,\"clients\":[";
    for (size_t i = 0; i < cs.size(); i++) {
        const Client& c = cs[i];
        if (i) r += ",";
        r += "{\"name\":" + Q(c.name) + ",\"id\":" + Q(c.id) + ",\"version\":" + Q(c.version) +
             ",\"mode\":" + Q(c.mode) + ",\"make\":" + Q(c.make) + ",\"model\":" + Q(c.model) +
             ",\"os\":" + Q(c.os) + ",\"os_version\":" + Q(c.osVersion);
        if (c.sdk) r += ",\"sdk\":" + Int(c.sdk);
        r += ",\"ua\":" + Q(c.ua) + "}";
    }
    return r + "]}";
}

static Str ScalarText(const Json& j) {
    if (j.isStr()) return j.str();
    if (j.isNum()) return Int((long)j.num());
    return "";
}

bool LoadClients(const Str& text, Vec<Client>& out) {
    Json d;
    out.clear();
    if (!Json::parse(text, d) || !d.isObj()) return false;
    const Json& arr = d.get("clients");
    for (size_t i = 0; i < arr.size(); i++) {
        const Json& c = arr.at(i);
        if (!c.isObj()) return false;
        if (c.has("enabled") && c.get("enabled").type() == Json::Bool && !c.get("enabled").b()) continue;
        static const char* const req[] = { "name", "id", "version", "ua", 0 };
        for (int k = 0; req[k]; k++) if (!c.get(req[k]).truthy()) { out.clear(); return false; }
        Client x;
        x.name = ScalarText(c.get("name")); x.id = ScalarText(c.get("id"));
        x.version = ScalarText(c.get("version")); x.ua = ScalarText(c.get("ua"));
        x.make = ScalarText(c.get("make")); x.model = ScalarText(c.get("model"));
        x.os = ScalarText(c.get("os")); x.osVersion = ScalarText(c.get("os_version"));
        x.mode = c.has("mode") ? ScalarText(c.get("mode")) : "hls";
        x.sdk = c.get("sdk").toInt();
        out.push_back(x);
    }
    if (out.empty()) return false;
    return true;
}

Request PlayerRequest(const Session& s, const Client& c, const Str& videoId) {
    Request r;
    Str ctx = "{\"clientName\":" + Q(c.name) + ",\"clientVersion\":" + Q(c.version) +
                      ",\"userAgent\":" + Q(c.ua) + ",\"hl\":\"en\",\"gl\":\"US\",\"deviceMake\":" +
                      Q(c.make.empty() ? "Apple" : c.make) + ",\"deviceModel\":" + Q(c.model) +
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
    AddHdr(r.headers, "Origin", "https://www.youtube.com");
    AddHdr(r.headers, "X-Goog-FieldMask", YT_PLAYER);
    if (!s.visitor.empty()) AddHdr(r.headers, "X-Goog-Visitor-Id", s.visitor);
    r.url = Str(kWww) + "player?prettyPrint=false";
    return r;
}

Str StreamHeaders(const Str& ua) {
    return "User-Agent: " + (ua.empty() ? DefaultClients().back().ua : ua);
}

bool HlsAudioPlaylist(const Str& master, const Str& group,
                      const Str& track, Str& uri) {
    Str g = "GROUP-ID=\"" + group + "\"";
    Str w = track.empty() ? "" : "YT-EXT-AUDIO-CONTENT-ID=\"" + track + "\"";
    Vec<Str> found;
    size_t at = 0;
    while (at <= master.size()) {
        size_t e = master.find('\n', at);
        Str line = master.substr(at, e == Str::npos ? Str::npos : e - at);
        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        if (StartsWith(line, "#EXT-X-MEDIA:") && Contains(line, "TYPE=AUDIO") && Contains(line, g.c_str()) &&
            Contains(line, "URI=\"")) found.push_back(line);
        if (e == Str::npos) break;
        at = e + 1;
    }
    if (found.empty()) return false;
    Str line = found[0];
    if (!w.empty())
        for (size_t i = 0; i < found.size(); i++) if (Contains(found[i], w.c_str())) { line = found[i]; break; }
    size_t i = line.find("URI=\"") + 5;
    size_t j = line.find('"', i);
    if (j == Str::npos) return false;
    uri = line.substr(i, j - i);
    return true;
}

// LRCLIB
static Str FirstArtist(const Str& a) {
    size_t c = a.find(',');
    return Strip(c == Str::npos ? a : a.substr(0, c));
}

Request LyricsRequest(const Str& title, const Str& artist, const Str& album, int secs) {
    Request r;
    r.url = "https://lrclib.net/api/get?track_name=" + UrlEncode(title) + "&artist_name=" +
            UrlEncode(FirstArtist(artist));
    if (!album.empty()) r.url += "&album_name=" + UrlEncode(album);
    if (secs) r.url += "&duration=" + Int(secs);
    AddHdr(r.headers, "User-Agent", kLrclibUa);
    return r;
}

Request LyricsSearchRequest(const Str& title, const Str& artist) {
    Request r;
    r.url = "https://lrclib.net/api/search?q=" + UrlEncode(title + " " + FirstArtist(artist));
    AddHdr(r.headers, "User-Agent", kLrclibUa);
    return r;
}

// account
Request AccountRequest(const Session& s) {
    return MusicRequest(s, "account/account_menu",
                        "\"deviceTheme\":\"DEVICE_THEME_SELECTED\","
                        "\"userInterfaceTheme\":\"USER_INTERFACE_THEME_DARK\"", "");
}
Request LibraryRequest(const Session& s, const Str& id) {
    return MusicRequest(s, "browse", "\"browseId\":" + Q(id), "");
}
Request RateRequest(const Session& s, const Str& vid, const Str& rating) {
    const char* ep = rating == "like" ? "like/like" : rating == "dislike" ? "like/dislike" : "like/removelike";
    return MusicRequest(s, ep, "\"target\":{\"videoId\":" + Q(vid) + "}", "");
}
// vid may hold several ids joined with ',' (video ids never contain one)
static Vec<Str> SplitIds(const Str& vid) {
    Vec<Str> out;
    size_t a = 0;
    while (a <= vid.size()) {
        size_t b = vid.find(",", a);
        if (b == Str::npos) b = vid.size();
        if (b > a) out.push_back(vid.substr(a, b - a));
        a = b + 1;
    }
    return out;
}

Request PlaylistAddRequest(const Session& s, const Str& plid, const Str& vid) {
    Str p = StartsWith(plid, "VL") ? plid.substr(2) : plid;
    Vec<Str> ids = SplitIds(vid);
    Str acts;
    for (size_t i = 0; i < ids.size(); i++) {
        if (i) acts += ",";
        acts += "{\"action\":\"ACTION_ADD_VIDEO\",\"addedVideoId\":" + Q(ids[i]) + "}";
    }
    return MusicRequest(s, "browse/edit_playlist",
                        "\"playlistId\":" + Q(p) + ",\"actions\":[" + acts + "]", "");
}
Request PlaylistCreateRequest(const Session& s, const Str& title, const Str& vid) {
    Str inner = "\"title\":" + Q(title) + ",\"description\":\"\",\"privacyStatus\":\"PRIVATE\"";
    Vec<Str> ids = SplitIds(vid);
    if (!ids.empty()) {
        inner += ",\"videoIds\":[";
        for (size_t i = 0; i < ids.size(); i++) { if (i) inner += ","; inner += Q(ids[i]); }
        inner += "]";
    }
    return MusicRequest(s, "playlist/create", inner, "");
}

// ------------------------------------------------------------------ parsing
static Str RunsText(const Json& t) {
    if (!t.truthy()) return "";
    if (t.has("simpleText")) return t.get("simpleText").str();
    Str out;
    const Json& runs = t.get("runs");
    for (size_t i = 0; i < runs.size(); i++) out += runs.at(i).get("text").str();
    return out;
}

Str ThumbUrl(const Json& thumbs, int size) {
    if (!thumbs.isArr() || thumbs.size() == 0) return "";
    const Json* best = 0;
    double bw = 0;
    for (size_t i = 0; i < thumbs.size(); i++) {
        const Json& t = thumbs.at(i);
        double w = t.get("width").num();
        if (!best || w < bw) { best = &t; bw = w; }
    }
    Str url = best->get("url").str();
    if (StartsWith(url, "//")) url = "https:" + url;
    if (Contains(url, "googleusercontent.com")) {
        size_t i = url.find("=w");
        if (i == Str::npos) i = url.find("=s");
        if (i != Str::npos && i > 0) url = url.substr(0, i);
        char b[48];
        sprintf(b, "=w%d-h%d-l90-rj", size, size);
        return url + b;
    }
    size_t m = url.find("i.ytimg.com/vi/");
    if (m != Str::npos) {
        size_t a = m + 15, e = url.find('/', a);
        if (e != Str::npos && e > a)
            return "https://i.ytimg.com/vi/" + url.substr(a, e - a) + "/" +
                   (size > 160 ? "hqdefault.jpg" : "mqdefault.jpg");
    }
    return url;
}

struct Ep { Kind kind; Str id, plid; Ep() : kind(KOther) {} };

static Ep EndpointOf(const Json& nav) {
    Ep e;
    if (!nav.truthy()) return e;
    const Json& w = nav.get("watchEndpoint");
    if (w.truthy() && w.get("videoId").truthy()) {
        e.kind = KSong; e.id = w.get("videoId").str(); e.plid = w.get("playlistId").str();
        return e;
    }
    const Json& wp = nav.get("watchPlaylistEndpoint");
    if (wp.truthy() && wp.get("playlistId").truthy()) {
        e.kind = KPlaylist; e.plid = wp.get("playlistId").str();
        return e;
    }
    const Json& b = nav.get("browseEndpoint");
    if (b.truthy() && b.get("browseId").truthy()) {
        const Str& pt = b.path("browseEndpointContextSupportedConfigs."
                                       "browseEndpointContextMusicConfig.pageType").str();
        const Str& bid = b.get("browseId").str();
        e.kind = KOther;
        if (Contains(pt, "ALBUM") || StartsWith(bid, "MPRE")) e.kind = KAlbum;
        else if (Contains(pt, "ARTIST") || Contains(pt, "USER_CHANNEL") || StartsWith(bid, "UC")) e.kind = KArtist;
        else if (Contains(pt, "PLAYLIST") || StartsWith(bid, "VL")) e.kind = KPlaylist;
        e.id = bid;
    }
    return e;
}

static void CleanSub(Vec<Str>& parts, Str& typeword) {
    typeword = "";
    if (parts.size() > 1)
        for (int i = 0; kTypeWords[i]; i++)
            if (parts[0] == kTypeWords[i]) { typeword = parts[0]; parts.erase(parts.begin()); return; }
}

static void Finish(Item& it) { it.durSecs = DurSeconds(it.dur); }

static bool ParseRli(const Json& r, Item& it) {
    const Json& cols = r.get("flexColumns");
    Vec<const Json*> texts;
    for (size_t i = 0; i < cols.size(); i++) {
        const Json& t = cols.at(i).path("musicResponsiveListItemFlexColumnRenderer.text");
        texts.push_back(&t);
    }
    if (texts.empty()) return false;
    it.title = RunsText(*texts[0]);
    Ep ep = EndpointOf(texts[0]->path("runs.0").get("navigationEndpoint"));
    const Json& vid = r.path("playlistItemData.videoId");
    if (vid.truthy()) { ep.kind = KSong; ep.id = vid.str(); }
    if (ep.id.empty()) {
        Ep e2 = EndpointOf(r.get("navigationEndpoint"));
        if (!e2.id.empty() || !e2.plid.empty()) ep = e2;
    }
    Ep pe = EndpointOf(r.path("overlay.musicItemThumbnailOverlayRenderer.content."
                              "musicPlayButtonRenderer.playNavigationEndpoint"));
    if (ep.id.empty() && !pe.id.empty()) { ep.kind = KSong; ep.id = pe.id; }
    if (!pe.plid.empty() && ep.plid.empty()) ep.plid = pe.plid;
    Vec<Str> parts;
    Str artist;
    if (texts.size() > 1) {
        const Json& runs = texts[1]->get("runs");
        Str cur;
        for (size_t i = 0; i < runs.size(); i++) {
            const Json& run = runs.at(i);
            const Str& t = run.get("text").str();
            if (t == kSep) { parts.push_back(cur); cur = ""; continue; }
            cur += t;
            if (artist.empty()) {
                Ep k3 = EndpointOf(run.get("navigationEndpoint"));
                if (k3.kind == KArtist) artist = t;
            }
        }
        if (!cur.empty()) parts.push_back(cur);
    }
    Str typeword;
    CleanSub(parts, typeword);
    if (typeword == "Video" && ep.kind == KSong) ep.kind = KVideo;
    if (!parts.empty() && IsDur(parts.back())) { it.dur = parts.back(); parts.pop_back(); }
    const Json& fixed = r.path("fixedColumns.0.musicResponsiveListItemFixedColumnRenderer.text");
    if (fixed.truthy() && it.dur.empty()) {
        Str ft = RunsText(fixed);
        if (IsDur(ft)) it.dur = ft;
    }
    if (artist.empty() && !parts.empty() && (ep.kind == KSong || ep.kind == KVideo)) artist = parts[0];
    Vec<Str> keep;
    for (size_t i = 0; i < parts.size(); i++) if (!parts[i].empty()) keep.push_back(parts[i]);
    it.sub = Join(keep, kSep);
    it.artist = artist;
    it.kind = ep.kind;
    it.id = ep.id;
    it.plid = ep.plid;
    it.thumb = ThumbUrl(r.path("thumbnail.musicThumbnailRenderer.thumbnail.thumbnails"), 120);
    Finish(it);
    return !it.title.empty() && !(it.id.empty() && it.plid.empty());
}

static bool ParseTri(const Json& r, Item& it) {
    it.title = RunsText(r.get("title"));
    Ep ep = EndpointOf(r.get("navigationEndpoint"));
    if (ep.id.empty()) ep = EndpointOf(r.path("title.runs.0").get("navigationEndpoint"));
    Ep pe = EndpointOf(r.path("thumbnailOverlay.musicItemThumbnailOverlayRenderer.content."
                              "musicPlayButtonRenderer.playNavigationEndpoint"));
    if (!pe.plid.empty() && ep.plid.empty()) ep.plid = pe.plid;
    Vec<Str> parts = Split(RunsText(r.get("subtitle")), kSep);
    Str typeword;
    CleanSub(parts, typeword);
    if (typeword == "Video" && ep.kind == KSong) ep.kind = KVideo;
    it.sub = Join(parts, kSep);
    if ((ep.kind == KSong || ep.kind == KVideo) && !parts.empty()) it.artist = parts[0];
    it.kind = ep.kind;
    it.id = ep.id;
    it.plid = ep.plid;
    it.thumb = ThumbUrl(r.path("thumbnailRenderer.musicThumbnailRenderer.thumbnail.thumbnails"), 120);
    Finish(it);
    return !it.title.empty() && !(it.id.empty() && it.plid.empty());
}

static bool ParsePpv(const Json& r, Item& it) {
    it.kind = KSong;
    it.id = r.get("videoId").str();
    it.title = RunsText(r.get("title"));
    Vec<Str> parts = Split(RunsText(r.get("longBylineText")), kSep);
    it.artist = parts[0];
    Vec<Str> keep;
    for (size_t i = 0; i < parts.size(); i++) {
        if (EndsWith(parts[i], " views") || EndsWith(parts[i], " likes") || EndsWith(parts[i], " plays")) continue;
        keep.push_back(parts[i]);
    }
    it.sub = Join(keep, kSep);
    it.dur = RunsText(r.get("lengthText"));
    it.thumb = ThumbUrl(r.path("thumbnail.thumbnails"), 120);
    Finish(it);
    return !it.id.empty();
}

static void ItemsOf(const Json& contents, Vec<Item>& out) {
    for (size_t i = 0; i < contents.size(); i++) {
        const Json& c = contents.at(i);
        Item it;
        bool ok = false;
        if (c.has("musicResponsiveListItemRenderer")) ok = ParseRli(c.get("musicResponsiveListItemRenderer"), it);
        else if (c.has("musicTwoRowItemRenderer")) ok = ParseTri(c.get("musicTwoRowItemRenderer"), it);
        else if (c.has("playlistPanelVideoRenderer")) ok = ParsePpv(c.get("playlistPanelVideoRenderer"), it);
        else if (c.has("playlistPanelVideoWrapperRenderer")) {
            const Json& p = c.path("playlistPanelVideoWrapperRenderer.primaryRenderer.playlistPanelVideoRenderer");
            if (p.truthy()) ok = ParsePpv(p, it);
        } else if (c.has("musicNavigationButtonRenderer")) {
            const Json& r = c.get("musicNavigationButtonRenderer");
            const Json& b = r.path("clickCommand.browseEndpoint");
            if (b.get("browseId").truthy()) {
                it.kind = KMood;
                it.id = b.get("browseId").str();
                it.params = b.get("params").str();
                it.title = RunsText(r.get("buttonText"));
                it.color = ((unsigned long)r.path("solid.leftStripeColor").num()) & 0xFFFFFFUL;
                ok = true;
            }
        }
        if (ok) out.push_back(it);
    }
}

static Str ContOf(const Json& holder) {
    return holder.path("continuations.0.nextContinuationData.continuation").str();
}

// newer answers end a list with a continuationItemRenderer instead
static Str NewContOf(const Json& contents) {
    size_t n = contents.size();
    if (n == 0) return "";
    return contents.at(n - 1).path("continuationItemRenderer.continuationEndpoint.continuationCommand.token").str();
}

// One shelf-ish renderer (key + body) -> shelf; false when it has no items.
static bool ShelfOf(const char* key, const Json& r, Shelf& sh) {
    Str k = key;
    if (k == "musicCarouselShelfRenderer") {
        const Json& h = r.path("header.musicCarouselShelfBasicHeaderRenderer");
        sh.title = RunsText(h.get("title"));
        sh.strap = RunsText(h.get("strapline"));
        ItemsOf(r.get("contents"), sh.items);
        sh.list = !sh.items.empty() && r.get("contents").at(0).has("musicResponsiveListItemRenderer");
    } else if (k == "musicShelfRenderer") {
        ItemsOf(r.get("contents"), sh.items);
        sh.title = RunsText(r.get("title"));
        sh.list = true;
        sh.cont = ContOf(r);
    } else if (k == "musicPlaylistShelfRenderer") {
        ItemsOf(r.get("contents"), sh.items);
        sh.list = true;
        sh.cont = ContOf(r);
        if (sh.cont.empty()) {
            sh.cont = NewContOf(r.get("contents"));
            sh.contNew = !sh.cont.empty();
        }
    } else {   // gridRenderer
        ItemsOf(r.get("items"), sh.items);
        sh.title = RunsText(r.path("header.gridHeaderRenderer.title"));
        sh.list = false;
    }
    return !sh.items.empty();
}

static void ShelvesOf(const Json& sections, Vec<Shelf>& out) {
    static const char* const keys[] = { "musicCarouselShelfRenderer", "musicShelfRenderer",
                                        "musicPlaylistShelfRenderer", "gridRenderer", 0 };
    for (size_t i = 0; i < sections.size(); i++) {
        const Json& s = sections.at(i);
        for (int k = 0; keys[k]; k++) {
            if (!s.has(keys[k])) continue;
            Shelf sh;
            if (ShelfOf(keys[k], s.get(keys[k]), sh)) out.push_back(sh);
            break;
        }
    }
}

bool ParseSearch(const Str& body, Vec<Item>& items, Str& cont) {
    Json d;
    items.clear(); cont = "";
    if (!Json::parse(body, d)) return false;
    const Json& cc = d.path("continuationContents.musicShelfContinuation");
    if (cc.truthy()) {
        ItemsOf(cc.get("contents"), items);
        cont = ContOf(cc);
        return true;
    }
    const Json& tabs = d.path("contents.tabbedSearchResultsRenderer.tabs");
    for (size_t t = 0; t < tabs.size(); t++) {
        Vec<Shelf> shelves;
        ShelvesOf(tabs.at(t).path("tabRenderer.content.sectionListRenderer.contents"), shelves);
        for (size_t i = 0; i < shelves.size(); i++) {
            for (size_t k = 0; k < shelves[i].items.size(); k++) items.push_back(shelves[i].items[k]);
            if (!shelves[i].cont.empty() && cont.empty()) cont = shelves[i].cont;
        }
        if (!items.empty()) break;
    }
    return true;
}

static void FeedOf(const Json& d, Vec<Shelf>& shelves, Str& cont) {
    const Json& cc = d.path("continuationContents.sectionListContinuation");
    if (cc.truthy()) {
        ShelvesOf(cc.get("contents"), shelves);
        cont = ContOf(cc);
        return;
    }
    const Json& tabs = d.path("contents.singleColumnBrowseResultsRenderer.tabs");
    for (size_t t = 0; t < tabs.size(); t++) {
        const Json& sl = tabs.at(t).path("tabRenderer.content.sectionListRenderer");
        if (sl.truthy()) {
            ShelvesOf(sl.get("contents"), shelves);
            if (cont.empty()) cont = ContOf(sl);
        }
    }
}

bool ParseFeed(const Str& body, Vec<Shelf>& shelves, Str& cont) {
    Json d;
    shelves.clear(); cont = "";
    if (!Json::parse(body, d)) return false;
    FeedOf(d, shelves, cont);
    return true;
}

bool ParseHome(const Str& body, Home& out) {
    Json d;
    out = Home();
    if (!Json::parse(body, d)) return false;
    FeedOf(d, out.shelves, out.cont);
    const Json& tabs = d.path("contents.singleColumnBrowseResultsRenderer.tabs");
    for (size_t t = 0; t < tabs.size(); t++) {
        const Json& chips = tabs.at(t).path("tabRenderer.content.sectionListRenderer.header.chipCloudRenderer.chips");
        for (size_t i = 0; i < chips.size(); i++) {
            const Json& r = chips.at(i).get("chipCloudChipRenderer");
            const Json& b = r.path("navigationEndpoint.browseEndpoint");
            if (b.get("browseId").truthy()) {
                Item it;
                it.kind = KChip;
                it.id = b.get("browseId").str();
                it.params = b.get("params").str();
                it.title = RunsText(r.get("text"));
                out.chips.push_back(it);
            }
        }
    }
    return true;
}

bool ParseSuggest(const Str& body, Vec<Str>& out) {
    Json d;
    out.clear();
    if (!Json::parse(body, d)) return false;
    const Json& secs = d.get("contents");
    for (size_t i = 0; i < secs.size(); i++) {
        const Json& cs = secs.at(i).path("searchSuggestionsSectionRenderer.contents");
        for (size_t j = 0; j < cs.size(); j++) {
            const Json& q = cs.at(j).path("searchSuggestionRenderer.navigationEndpoint.searchEndpoint.query");
            if (q.truthy()) {
                bool dup = false;
                for (size_t k = 0; k < out.size(); k++) if (out[k] == q.str()) dup = true;
                if (!dup) out.push_back(q.str());
            }
        }
    }
    return true;
}

static const Json& NextTabs(const Json& d) {
    return d.path("contents.singleColumnMusicWatchNextResultsRenderer.tabbedRenderer."
                  "watchNextTabbedResultsRenderer.tabs");
}

bool ParseNext(const Str& body, Vec<Item>& items) {
    Json d;
    items.clear();
    if (!Json::parse(body, d)) return false;
    const Json& tabs = NextTabs(d);
    for (size_t t = 0; t < tabs.size(); t++) {
        const Json& c = tabs.at(t).path("tabRenderer.content.musicQueueRenderer.content.playlistPanelRenderer.contents");
        if (c.truthy()) { ItemsOf(c, items); return true; }
    }
    return true;
}

bool ParseNextFull(const Str& body, NextInfo& out) {
    Json d;
    out = NextInfo();
    if (!ParseNext(body, out.items)) return false;
    Json::parse(body, d);
    const Json& tabs = NextTabs(d);
    for (size_t t = 0; t < tabs.size(); t++) {
        const Str& bid = tabs.at(t).path("tabRenderer.endpoint.browseEndpoint.browseId").str();
        if (StartsWith(bid, "MPTR")) out.related = bid;
        else if (StartsWith(bid, "MPLY")) out.lyrics = bid;
    }
    return true;
}

bool ParseBrowseMore(const Str& body, Vec<Item>& items, Str& cont, bool& isNew) {
    Json d;
    items.clear(); cont = ""; isNew = false;
    if (!Json::parse(body, d)) return false;
    const Json& cc = d.path("continuationContents.musicPlaylistShelfContinuation");
    if (cc.truthy()) {
        ItemsOf(cc.get("contents"), items);
        cont = ContOf(cc);
        if (cont.empty()) { cont = NewContOf(cc.get("contents")); isNew = !cont.empty(); }
        return true;
    }
    const Json& acts = d.get("onResponseReceivedActions");
    for (size_t i = 0; i < acts.size(); i++) {
        const Json& ci = acts.at(i).path("appendContinuationItemsAction.continuationItems");
        if (!ci.truthy()) continue;
        ItemsOf(ci, items);
        cont = NewContOf(ci);
        isNew = !cont.empty();
        break;
    }
    return true;
}

bool ParseBrowse(const Str& body, Page& page) {
    Json d;
    page = Page();
    if (!Json::parse(body, d)) return false;
    const Json& h1 = d.path("header.musicImmersiveHeaderRenderer");
    if (h1.truthy()) {
        page.title = RunsText(h1.get("title"));
        page.thumb = ThumbUrl(h1.path("thumbnail.musicThumbnailRenderer.thumbnail.thumbnails"), 226);
    }
    const Json& h2 = d.path("header.musicVisualHeaderRenderer");
    if (h2.truthy()) {
        page.title = RunsText(h2.get("title"));
        page.thumb = ThumbUrl(h2.path("foregroundThumbnail.musicThumbnailRenderer.thumbnail.thumbnails"), 226);
    }
    const Json& two = d.path("contents.twoColumnBrowseResultsRenderer");
    if (two.truthy()) {
        const Json& tabs = two.get("tabs");
        for (size_t t = 0; t < tabs.size(); t++) {
            const Json& cs = tabs.at(t).path("tabRenderer.content.sectionListRenderer.contents");
            for (size_t i = 0; i < cs.size(); i++) {
                const Json& r = cs.at(i).get("musicResponsiveHeaderRenderer");
                if (!r.truthy()) continue;
                page.title = RunsText(r.get("title"));
                Vec<Str> subs;
                Str a = RunsText(r.get("straplineTextOne")), b = RunsText(r.get("subtitle"));
                if (!a.empty()) subs.push_back(a);
                if (!b.empty()) subs.push_back(b);
                page.sub = Join(subs, kSep);
                page.thumb = ThumbUrl(r.path("thumbnail.musicThumbnailRenderer.thumbnail.thumbnails"), 226);
                const Json& btns = r.get("buttons");
                for (size_t k = 0; k < btns.size(); k++) {
                    Ep e = EndpointOf(btns.at(k).path("musicPlayButtonRenderer.playNavigationEndpoint"));
                    if (!e.plid.empty()) page.plid = e.plid;
                }
            }
        }
        ShelvesOf(two.path("secondaryContents.sectionListRenderer.contents"), page.shelves);
    }
    const Json& sl = d.path("contents.sectionListRenderer.contents");
    if (sl.truthy()) ShelvesOf(sl, page.shelves);
    const Json& one = d.path("contents.singleColumnBrowseResultsRenderer.tabs");
    for (size_t t = 0; t < one.size(); t++)
        ShelvesOf(one.at(t).path("tabRenderer.content.sectionListRenderer.contents"), page.shelves);
    // album tracks carry no artwork of their own: use the album's
    Str small = Replace(page.thumb, "=w226-h226", "=w120-h120");
    for (size_t s = 0; s < page.shelves.size(); s++)
        for (size_t i = 0; i < page.shelves[s].items.size(); i++) {
            Item& it = page.shelves[s].items[i];
            if (it.thumb.empty()) it.thumb = small;
            if (it.plid.empty() && !page.plid.empty() && (it.kind == KSong || it.kind == KVideo))
                it.plid = page.plid;
        }
    if (page.plid.empty()) {
        for (size_t s = 0; s < page.shelves.size() && page.plid.empty(); s++)
            for (size_t i = 0; i < page.shelves[s].items.size(); i++) {
                const Item& it = page.shelves[s].items[i];
                if (!it.plid.empty() && (it.kind == KSong || it.kind == KVideo)) { page.plid = it.plid; break; }
            }
    }
    return true;
}

// int(x) of a JSON string or number; 0 when unusable
static long ToLL(const Json& j) {
    if (j.isNum()) return (long)j.num();
    if (j.isStr()) {
        const Str& s = j.str();
        if (s.empty()) return 0;
        size_t i = 0;
        if (s[0] == '-') i = 1;
        if (i >= s.size()) return 0;
        for (size_t k = i; k < s.size(); k++) if (s[k] < '0' || s[k] > '9') return 0;
        return (long)strtod(s.c_str(), 0);
    }
    return 0;
}

static int B64(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '-' || c == '+') return 62;
    if (c == '_' || c == '/') return 63;
    return -1;
}

// xtags (URL-safe base64 of a protobuf) holds acont=original on the original audio track
static bool IsOriginal(const Str& xtags) {
    Str raw;
    unsigned long acc = 0;
    int bits = 0;
    for (size_t i = 0; i < xtags.size(); i++) {
        if (xtags[i] == '=') break;
        int v = B64(xtags[i]);
        if (v < 0) return false;
        acc = (acc << 6) | (unsigned long)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; raw += (char)((acc >> bits) & 0xFF); }
    }
    return raw.find(Str("\x05" "acont\x12\x08" "original")) != Str::npos;
}

static const Json* AudioFormat(const Json& fmts, int itag) {
    Vec<const Json*> same;
    for (size_t i = 0; i < fmts.size(); i++)
        if (fmts.at(i).get("itag").isNum() && fmts.at(i).get("itag").toInt() == itag) same.push_back(&fmts.at(i));
    for (size_t i = 0; i < same.size(); i++)
        if (same[i]->get("xtags").truthy() && IsOriginal(same[i]->get("xtags").str())) return same[i];
    for (size_t i = 0; i < same.size(); i++) {
        const Json& dflt = same[i]->path("audioTrack.audioIsDefault");
        if (dflt.type() == Json::Bool && dflt.b()) return same[i];
    }
    return same.empty() ? 0 : same[0];
}

bool ParsePlayer(const Str& body, PlayerInfo& out) {
    Json d;
    out = PlayerInfo();
    if (!Json::parse(body, d)) return false;
    const Json& st = d.get("playabilityStatus");
    out.status = st.get("status").truthy() ? st.get("status").str() : "?";
    out.reason = st.get("reason").str();
    out.title = d.path("videoDetails.title").str();
    out.author = d.path("videoDetails.author").str();
    const Json& sd = d.get("streamingData");
    const Json& ld = d.path("playerConfig.audioConfig.loudnessDb");
    if (ld.isNum()) { out.hasLoudness = true; out.loudness = ld.num(); }
    out.expires = (long)ToLL(sd.get("expiresInSeconds"));
    if (out.status == "OK") out.hls = sd.get("hlsManifestUrl").str();
    const Json* f = AudioFormat(sd.get("adaptiveFormats"), 140);
    if (f) {
        out.track = f->path("audioTrack.id").str();
        out.durationMs = ToLL(f->get("approxDurationMs"));
        out.length = ToLL(f->get("contentLength"));
        if (f->get("url").truthy()) { out.url = f->get("url").str(); out.itag = 140; }
    }
    if (out.status == "OK" && out.url.empty() && out.hls.empty()) out.reason = "no playable audio stream";
    return true;
}

bool ParseLyrics(const Str& body, Lyrics& out) {
    Json d;
    out = Lyrics();
    if (!Json::parse(body, d)) return false;
    const Json* o = &d;
    if (d.isArr()) {
        const Json* pick = 0;
        for (size_t i = 0; i < d.size(); i++)
            if (d.at(i).get("syncedLyrics").truthy()) { pick = &d.at(i); break; }
        if (!pick && d.size()) pick = &d.at(0);
        if (!pick) return false;
        o = pick;
    }
    if (!o->truthy()) return false;
    const Str& synced = o->get("syncedLyrics").str();
    if (!synced.empty()) {
        Vec<Str> ls = Split(synced, "\n");
        for (size_t i = 0; i < ls.size(); i++) {
            const Str& l = ls[i];
            size_t rb = l.find(']');
            if (l.empty() || l[0] != '[' || rb == Str::npos) continue;
            Str ts = l.substr(1, rb - 1), txt = l.substr(rb + 1);
            size_t colon = ts.find(':');
            if (colon == Str::npos) continue;
            Str m = Strip(ts.substr(0, colon)), sec = Strip(ts.substr(colon + 1));
            bool digits = !m.empty() && !sec.empty();
            for (size_t k = 0; k < m.size(); k++) if (m[k] < '0' || m[k] > '9') digits = false;
            char* end = 0;
            double sv = digits ? strtod(sec.c_str(), &end) : 0;
            if (!digits || !end || *end || sec[0] == '-' || sec[0] == '+') continue;
            LyricLine ln;
            ln.ms = (long)((atol(m.c_str()) * 60 + sv) * 1000);
            ln.text = Strip(txt);
            out.lines.push_back(ln);
        }
        if (!out.lines.empty()) { out.synced = true; return true; }
    }
    const Str& plain = o->get("plainLyrics").str();
    if (!plain.empty()) {
        Vec<Str> ls = Split(plain, "\n");
        for (size_t i = 0; i < ls.size(); i++) {
            LyricLine ln;
            ln.ms = 0;
            ln.text = Strip(ls[i]);
            out.lines.push_back(ln);
        }
        out.synced = false;
        return true;
    }
    return false;
}

// first value of key anywhere in d (depth-first, Null counts as missing)
static const Json* FindKey(const Json& d, const char* key, int depth) {
    if (depth > 30) return 0;
    if (d.isObj() && d.has(key) && !d.get(key).isNull()) return &d.get(key);
    if (!d.isObj() && !d.isArr()) return 0;
    for (size_t i = 0; i < d.size(); i++) {
        const Json* r = FindKey(d.at(i), key, depth + 1);
        if (r) return r;
    }
    return 0;
}

struct Sec { const char* key; const Json* node; };

static void Sections(const Json& d, Vec<Sec>& out, int depth) {
    static const char* const keys[] = { "gridRenderer", "musicShelfRenderer", "musicPlaylistShelfRenderer",
                                        "musicCarouselShelfRenderer", 0 };
    if (depth > 30) return;
    if (d.isObj()) {
        for (int k = 0; keys[k]; k++)
            if (d.has(keys[k])) { Sec x; x.key = keys[k]; x.node = &d.get(keys[k]); out.push_back(x); return; }
        for (size_t i = 0; i < d.size(); i++) Sections(d.at(i), out, depth + 1);
    } else if (d.isArr()) {
        for (size_t i = 0; i < d.size(); i++) Sections(d.at(i), out, depth + 1);
    }
}

bool ParseAccount(const Str& body, Account& out) {
    Json d;
    out = Account();
    if (!Json::parse(body, d)) return false;
    const Json* h = FindKey(d, "activeAccountHeaderRenderer", 0);
    if (!h || !h->truthy()) return false;
    out.name = RunsText(h->get("accountName"));
    out.handle = RunsText(h->get("channelHandle"));
    out.photo = ThumbUrl(h->path("accountPhoto.thumbnails"), 96);
    return true;
}

bool ParseLibrary(const Str& body, Vec<Shelf>& shelves, Str& cont) {
    Json d;
    shelves.clear(); cont = "";
    if (!Json::parse(body, d)) return false;
    Vec<Sec> secs;
    Sections(d.get("contents"), secs, 0);
    for (size_t i = 0; i < secs.size(); i++) {
        Shelf sh;
        if (ShelfOf(secs[i].key, *secs[i].node, sh)) shelves.push_back(sh);
    }
    const Json* c = FindKey(d.get("contents"), "nextContinuationData", 0);
    if (c) cont = c->get("continuation").str();
    return true;
}

bool ParseOk(const Str& body) { Json d; return Json::parse(body, d); }

bool ParsePlaylistEdit(const Str& body) {
    Json d;
    if (!Json::parse(body, d)) return false;
    return Contains(d.get("status").str(), "SUCCEEDED");
}

bool ParsePlaylistCreate(const Str& body, Str& id) {
    Json d;
    id = "";
    if (!Json::parse(body, d)) return false;
    id = d.get("playlistId").str();
    return !id.empty();
}

} // namespace yt
