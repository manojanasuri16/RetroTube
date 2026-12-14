// Host tests for core/ytv: request builders and the parsers, against real answers saved by
// tools/yt_formats_probe.py --fixtures (tests/data/fixtures, captured 2026-12-14).
#include "check.h"
#include "../core/ytv.h"
#include <stdio.h>
#include <stdlib.h>

using namespace yt;

static Str ReadFile(const char* name) {
    char path[256];
    sprintf(path, strchr(name, '/') ? "data/%s" : "data/fixtures/%s", name);
    FILE* f = fopen(path, "rb");
    if (!f) { printf("missing %s\n", path); return Str(); }
    Str s;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}

static bool Has(const Str& s, const char* sub) { return s.find(sub) != Str::npos; }

static void TestText() {
    Json j;
    CHECK(Json::parse(Str("{\"a\":{\"simpleText\":\"x y\"},\"b\":{\"runs\":[{\"text\":\"p\"},{\"text\":\"q\"}]},"
                          "\"c\":{\"content\":\"vm\"},\"d\":\"plain\"}"), j));
    CHECK_EQ(VText(j.get("a")), "x y");
    CHECK_EQ(VText(j.get("b")), "pq");
    CHECK_EQ(VText(j.get("c")), "vm");
    CHECK_EQ(VText(j.get("d")), "plain");
    CHECK_EQ(VText(j.get("none")), "");
    CHECK_EQ(VideoThumb("abc"), "https://i.ytimg.com/vi/abc/mqdefault.jpg");
}

static void TestRequests() {
    Session s;
    s.visitor = "VIS";
    s.version = "2.20261210.10.00";
    Request r = VSearchRequest(s, "nokia \"808\"", "playlists");
    CHECK_EQ(r.url, "https://www.youtube.com/youtubei/v1/search?prettyPrint=false");
    CHECK(Has(r.body, "\"query\":\"nokia \\\"808\\\"\""));
    CHECK(Has(r.body, "\"params\":\"EgIQAw%3D%3D\""));
    CHECK(Has(r.body, "\"clientName\":\"WEB\""));
    CHECK(Has(r.body, "\"clientVersion\":\"2.20261210.10.00\""));
    CHECK(Has(r.body, "\"visitorData\":\"VIS\""));
    CHECK(Has(r.headers, "X-YouTube-Client-Name: 1"));
    CHECK(Has(r.headers, "X-Goog-Visitor-Id: VIS"));
    CHECK(!Has(r.headers, "Authorization"));
    CHECK(!Has(r.headers, "Cookie"));
    CHECK(!Has(VSearchRequest(s, "x").body, "params"));

    r = VChannelVideosRequest(s, "UCSMOQeBJ2RAnuFungnQOxLg");
    CHECK_EQ(r.url, "https://www.youtube.com/youtubei/v1/browse?prettyPrint=false");
    CHECK(Has(r.body, "\"browseId\":\"UCSMOQeBJ2RAnuFungnQOxLg\""));
    CHECK(Has(r.body, "\"params\":\"EgZ2aWRlb3PyBgQKAjoA\""));
    CHECK(Has(VPlaylistRequest(s, "PL1").body, "\"browseId\":\"VLPL1\""));
    CHECK(Has(VNextRequest(s, "vid1").body, "\"videoId\":\"vid1\""));
    CHECK(Has(VNextRequest(s, "vid1", "PL2").body, "\"playlistId\":\"PL2\""));
    r = VMoreRequest(s, "next", "TOK");
    CHECK_EQ(r.url, "https://www.youtube.com/youtubei/v1/next?prettyPrint=false");
    CHECK(Has(r.body, "\"continuation\":\"TOK\""));

    r = VSuggestRequest("nokia 808");
    CHECK_EQ(r.url, "https://suggestqueries-clients6.youtube.com/complete/search?client=youtube&ds=yt&hl=en&q=nokia%20808");
    CHECK(r.body.empty());

    // player: video field mask, no cookie even when signed in
    s.cookie = "SAPISID=abc/def; SID=zzz";
    s.now = 1700000000;
    const Vec<Client>& cl = DefaultClients();
    CHECK(cl.size() >= 2);
    r = VPlayerRequest(s, cl[0], "aqz-KE-bpKQ");
    CHECK_EQ(r.url, "https://www.youtube.com/youtubei/v1/player?prettyPrint=false");
    CHECK(Has(r.body, "\"videoId\":\"aqz-KE-bpKQ\""));
    CHECK(Has(r.headers, "X-Goog-FieldMask: "));
    CHECK(Has(r.headers, "adaptiveFormats(itag,url,signatureCipher,mimeType,width,height,fps"));
    CHECK(!Has(r.headers, "Cookie"));
    CHECK(!Has(r.headers, "Authorization"));

    // signed in: SAPISIDHASH for the www.youtube.com origin (same vector as the PC probe)
    r = VHomeRequest(s);
    CHECK(Has(r.body, "\"browseId\":\"FEwhat_to_watch\""));
    CHECK(Has(r.headers, "Authorization: SAPISIDHASH 1700000000_747622f274182ecf105054645d6a0093199ab03d"));
    CHECK(Has(r.headers, "Cookie: SAPISID=abc/def; SID=zzz; SOCS=CAI"));
    CHECK(Has(r.headers, "X-Origin: https://www.youtube.com"));
    CHECK(Has(r.headers, "X-Goog-AuthUser: 0"));
    CHECK(Has(VSubscriptionsRequest(s).body, "FEsubscriptions"));
    CHECK(Has(VHistoryRequest(s).body, "FEhistory"));
    CHECK(Has(VWatchLaterRequest(s).body, "\"VLWL\""));
    CHECK(Has(VLikedRequest(s).body, "\"VLLL\""));
    r = VLikeRequest(s, "v9", 1);
    CHECK_EQ(r.url, "https://www.youtube.com/youtubei/v1/like/like?prettyPrint=false");
    CHECK(Has(r.body, "\"target\":{\"videoId\":\"v9\"}"));
    CHECK(Has(VLikeRequest(s, "v9", 0).url, "/like/removelike?"));
    CHECK(Has(VLikeRequest(s, "v9", -1).url, "/like/dislike?"));
    r = VSubscribeRequest(s, "UCabc", true);
    CHECK(Has(r.url, "/subscription/subscribe?"));
    CHECK(Has(r.body, "\"channelIds\":[\"UCabc\"]"));
    CHECK(Has(VSubscribeRequest(s, "UCabc", false).url, "/subscription/unsubscribe?"));

    Str vis, ver;
    ParseVSession("x \"VISITOR_DATA\":\"Cgt%3D\",\"INNERTUBE_CLIENT_VERSION\":\"2.2026\" y", vis, ver);
    CHECK_EQ(vis, "Cgt=");
    CHECK_EQ(ver, "2.2026");
}

static void TestSearch() {
    VFeed f;
    CHECK(ParseVFeed(ReadFile("search.json"), f));
    CHECK(f.items.size() == 20);       // 20 videos; the ad and the two Shorts shelves are skipped
    CHECK(!f.cont.empty());
    if (f.items.size() < 20) return;
    const VItem& a = f.items[0];
    CHECK(a.kind == VKVideo);
    CHECK_EQ(a.id, "AUJFAx9rsVc");
    CHECK(Has(a.title, "Nokia 808 PureView / Nokia Lumia 1020 (2013)"));
    CHECK_EQ(a.channel, "MrMobile [Michael Fisher]");
    CHECK_EQ(a.channelId, "UCSOpcUkE-is7u7c4AkLgqTw");
    CHECK_EQ(a.badge, "15:08");
    CHECK(a.durSecs == 908);
    CHECK_EQ(a.meta, "543K views \xC2\xB7 3 years ago");
    CHECK_EQ(a.thumb, "https://i.ytimg.com/vi/AUJFAx9rsVc/mqdefault.jpg");
    CHECK(!a.live);
    CHECK(Has(a.avatar, "https://yt3.ggpht.com/"));
    size_t nAv = 0;
    for (size_t i = 0; i < f.items.size(); i++) if (Has(f.items[i].avatar, "https://")) nAv++;
    CHECK(nAv == f.items.size());       // every search video has its channel picture
    CHECK_EQ(f.items[19].id, "PalH_bSSXKI");

    VFeed m;
    CHECK(ParseVFeed(ReadFile("search_more.json"), m));
    CHECK(m.items.size() == 17);
    CHECK(!m.cont.empty());
    if (m.items.size()) CHECK_EQ(m.items[0].id, "uGEVgSCD56o");

    VFeed p;
    CHECK(ParseVFeed(ReadFile("search_playlists.json"), p));
    CHECK(p.items.size() == 20);
    if (p.items.size()) {
        CHECK(p.items[0].kind == VKPlaylist);
        CHECK_EQ(p.items[0].id, "PLCFMyPDu-Tb5PxlQbFovMtfYbPYWjwaRm");
        CHECK_EQ(p.items[0].title, "Symbian Games");
        CHECK_EQ(p.items[0].channel, "Chlorum17");
        CHECK_EQ(p.items[0].channelId, "UCFr4H8TJBpc-P3XAZlsRyuA");
        CHECK_EQ(p.items[0].badge, "11 videos");
        CHECK(p.items[0].durSecs == 0);
        CHECK(Has(p.items[0].thumb, "https://i.ytimg.com/vi/5X1fWjJrv60/"));
    }
    VFeed bad;
    CHECK(!ParseVFeed("not json", bad));
}

static void TestSuggest() {
    Vec<Str> s;
    CHECK(ParseVSuggest(ReadFile("suggest.json"), s));
    CHECK(s.size() == 14);
    if (s.size() == 14) {
        CHECK_EQ(s[0], "nokia 808");
        CHECK_EQ(s[13], "nokia 808 buy online");
    }
    Vec<Str> e;
    CHECK(ParseVSuggest("window.google.ac.h([\"q\",[],{\"k\":1}])", e));
    CHECK(e.size() == 0);
    CHECK(!ParseVSuggest("<html>", e));
}

static void TestWatch() {
    VWatch w;
    CHECK(ParseVWatch(ReadFile("next.json"), w));
    CHECK_EQ(w.title, "Big Buck Bunny 60fps 4K - Official Blender Foundation Short Film");
    CHECK_EQ(w.views, "23,693,805 views");
    CHECK_EQ(w.date, "Nov 10, 2014");
    CHECK_EQ(w.channel, "Blender");
    CHECK_EQ(w.channelId, "UCSMOQeBJ2RAnuFungnQOxLg");
    CHECK_EQ(w.subs, "1.26M subscribers");
    CHECK_EQ(w.likes, "110K");
    CHECK_EQ(w.shortViews, "23M views");
    CHECK_EQ(w.age, "12 years ago");
    CHECK(w.subscribed == 0);
    CHECK(Has(w.channelThumb, "https://"));
    CHECK(Has(w.description, "UHD High Frame rate version of the iconic short film"));
    CHECK(w.related.size() == 20);
    CHECK(!w.relatedCont.empty());
    CHECK(!w.commentsCont.empty());
    CHECK(w.relatedCont != w.commentsCont);
    if (w.related.size() >= 2) {
        const VItem& r = w.related[0];
        CHECK(r.kind == VKVideo);
        CHECK_EQ(r.id, "xOXolSQcEb4");
        CHECK_EQ(r.title, "SNOW BEAR - A Hand-Drawn Animated Short Film (4K) by Aaron Blaise");
        CHECK_EQ(r.channel, "The Art of Aaron Blaise");
        CHECK_EQ(r.channelId, "UC0lLeNdvLrFozQRsQ1TQiAw");
        CHECK_EQ(r.meta, "12M views \xC2\xB7 1y ago");
        CHECK_EQ(r.badge, "11:46");
        CHECK(r.durSecs == 706);
        CHECK_EQ(w.related[1].id, "3jefvT7DgUU");
        CHECK_EQ(w.related[1].title, "Walt Disney - Bambi (part1)");
    }
}

static void TestComments() {
    VComments c;
    CHECK(ParseVComments(ReadFile("comments.json"), c));
    CHECK_EQ(c.count, "5,271");
    CHECK(c.items.size() == 20);
    CHECK(!c.cont.empty());
    if (c.items.size() >= 2) {
        CHECK_EQ(c.items[0].author, "@BergsArt");
        CHECK_EQ(c.items[0].authorId, "UCK40BkhHK2_YfdRZHuqJaqQ");
        CHECK(Has(c.items[0].text, "90% - Big Chungus"));
        CHECK_EQ(c.items[0].likes, "2.7K");
        CHECK_EQ(c.items[0].replies, "21");
        CHECK_EQ(c.items[0].published, "7 years ago");
        CHECK_EQ(c.items[1].author, "@sergddr");
        CHECK_EQ(c.items[1].text, "Big Chungus: Story mode");
        CHECK_EQ(c.items[1].likes, "2.6K");
        CHECK_EQ(c.items[1].replies, "45");
        CHECK(!c.items[1].byCreator);
    }
}

static void TestChannel() {
    VChannel ch;
    CHECK(ParseVChannel(ReadFile("channel_videos.json"), ch));
    CHECK_EQ(ch.id, "UCSMOQeBJ2RAnuFungnQOxLg");
    CHECK_EQ(ch.title, "Blender");
    CHECK_EQ(ch.handle, "@BlenderOfficial");
    CHECK_EQ(ch.subs, "1.26M subscribers");
    CHECK_EQ(ch.videoCount, "1.5K videos");
    CHECK(Has(ch.avatar, "https://yt3.googleusercontent.com/"));
    CHECK(Has(ch.description, "Official YouTube channel for Blender"));
    CHECK(ch.videos.items.size() == 30);
    CHECK(!ch.videos.cont.empty());
    if (ch.videos.items.size()) {
        const VItem& v = ch.videos.items[0];
        CHECK_EQ(v.id, "pvUy69I_Xuk");
        CHECK(Has(v.title, "Blender 5.3! Official Overview"));
        CHECK_EQ(v.channel, "");        // one channel's own list: no channel line
        CHECK_EQ(v.meta, "360K views \xC2\xB7 1 month ago");
        CHECK_EQ(v.badge, "28:01");
    }
}

static void TestPlaylist() {
    VPlaylist p;
    CHECK(ParseVPlaylist(ReadFile("playlist.json"), p));
    CHECK_EQ(p.id, "PLCFMyPDu-Tb5PxlQbFovMtfYbPYWjwaRm");
    CHECK_EQ(p.title, "Symbian Games");
    CHECK_EQ(p.owner, "Chlorum17");
    CHECK_EQ(p.ownerId, "UCFr4H8TJBpc-P3XAZlsRyuA");
    CHECK(p.items.items.size() == 11);
    CHECK(!p.items.cont.empty());   // YouTube sends a token even for a short playlist (next page empty)
    if (p.items.items.size() == 11) {
        CHECK_EQ(p.items.items[0].id, "5X1fWjJrv60");
        CHECK_EQ(p.items.items[0].channel, "Chlorum17");
        CHECK_EQ(p.items.items[0].meta, "15K views \xC2\xB7 5 years ago");
        CHECK_EQ(p.items.items[0].badge, "1:38:10");
        CHECK(p.items.items[0].durSecs == 5890);
        CHECK_EQ(p.items.items[10].id, "svamPLSNXhE");
    }
}

// A trimmed player answer in the shape the PC probe saw from VISIONOS (2026-12-14).
static const char* kPlayer =
    "{\"playabilityStatus\":{\"status\":\"OK\"},"
    "\"videoDetails\":{\"videoId\":\"aqz-KE-bpKQ\",\"title\":\"Big Buck Bunny\",\"author\":\"Blender\","
    "\"lengthSeconds\":\"635\",\"isLive\":false},"
    "\"streamingData\":{\"expiresInSeconds\":\"21540\",\"hlsManifestUrl\":\"https://m/hls\","
    "\"formats\":[{\"itag\":18,\"signatureCipher\":\"s=x&url=y\",\"mimeType\":\"video/mp4; codecs=\\\"avc1.42001E, mp4a.40.2\\\"\","
    "\"width\":640,\"height\":360}],"
    "\"adaptiveFormats\":["
    "{\"itag\":299,\"url\":\"https://v/299\",\"mimeType\":\"video/mp4; codecs=\\\"avc1.64002a\\\"\",\"width\":1920,\"height\":1080,\"fps\":60,\"bitrate\":4000000},"
    "{\"itag\":298,\"url\":\"https://v/298\",\"mimeType\":\"video/mp4; codecs=\\\"avc1.4d4020\\\"\",\"width\":1280,\"height\":720,\"fps\":60,\"bitrate\":2000000},"
    "{\"itag\":135,\"url\":\"https://v/135\",\"mimeType\":\"video/mp4; codecs=\\\"avc1.4d401f\\\"\",\"width\":854,\"height\":480,\"fps\":30,\"bitrate\":405000,\"contentLength\":\"30000000\"},"
    "{\"itag\":244,\"url\":\"https://v/244\",\"mimeType\":\"video/webm; codecs=\\\"vp9\\\"\",\"width\":854,\"height\":480,\"fps\":30},"
    "{\"itag\":134,\"url\":\"https://v/134\",\"mimeType\":\"video/mp4; codecs=\\\"avc1.4d401e\\\"\",\"width\":640,\"height\":360,\"fps\":30,\"bitrate\":250000,\"contentLength\":\"18900000\",\"approxDurationMs\":\"634533\",\"qualityLabel\":\"360p\"},"
    "{\"itag\":160,\"url\":\"https://v/160\",\"mimeType\":\"video/mp4; codecs=\\\"avc1.4d400c\\\"\",\"width\":256,\"height\":144,\"fps\":30},"
    "{\"itag\":251,\"url\":\"https://a/251\",\"mimeType\":\"audio/webm; codecs=\\\"opus\\\"\"},"
    "{\"itag\":139,\"url\":\"https://a/139\",\"mimeType\":\"audio/mp4; codecs=\\\"mp4a.40.5\\\"\",\"contentLength\":\"3900000\"},"
    "{\"itag\":140,\"url\":\"https://a/140-dub\",\"mimeType\":\"audio/mp4; codecs=\\\"mp4a.40.2\\\"\",\"audioTrack\":{\"id\":\"de.3\",\"audioIsDefault\":false}},"
    "{\"itag\":140,\"url\":\"https://a/140\",\"mimeType\":\"audio/mp4; codecs=\\\"mp4a.40.2\\\"\",\"contentLength\":\"10300000\",\"audioTrack\":{\"id\":\"en.4\",\"audioIsDefault\":true}}"
    "]}}";

static void TestPlayer() {
    VPlayer p;
    CHECK(ParseVPlayer(kPlayer, p));
    CHECK_EQ(p.status, "OK");
    CHECK_EQ(p.videoId, "aqz-KE-bpKQ");
    CHECK_EQ(p.title, "Big Buck Bunny");
    CHECK_EQ(p.hls, "https://m/hls");
    CHECK(p.lengthSecs == 635);
    CHECK(p.expires == 21540);
    CHECK(!p.live);
    CHECK(p.formats.size() == 11);
    if (p.formats.size() == 11) {
        CHECK(p.formats[0].itag == 18 && p.formats[0].cipher && p.formats[0].muxed());
        CHECK(p.formats[5].itag == 134 && p.formats[5].isAvc() && !p.formats[5].muxed());
        CHECK(p.formats[5].length == 18900000 && p.formats[5].durationMs == 634533);
        CHECK_EQ(p.formats[5].codecs, "avc1.4d401e");
        CHECK_EQ(p.formats[5].quality, "360p");
        CHECK(!p.formats[4].isAvc());
        CHECK(p.formats[8].isAac() && !p.formats[7].isAac());
        CHECK(!p.formats[9].audioDefault && p.formats[10].audioDefault);
    }
    VFormat v, a;
    CHECK(PickStreams(p, 360, 30, v, a));
    CHECK(v.itag == 134);
    CHECK_EQ(a.url, "https://a/140");          // the default audio track, not the dub
    CHECK(PickStreams(p, 480, 30, v, a) && v.itag == 135);
    CHECK(PickStreams(p, 720, 30, v, a) && v.itag == 135);   // 720p here is 60 fps only
    CHECK(PickStreams(p, 720, 60, v, a) && v.itag == 298);
    CHECK(PickStreams(p, 200, 30, v, a) && v.itag == 160);
    CHECK(PickStreams(p, 100, 30, v, a) && v.itag == 160);   // nothing that low: the lowest
    Vec<int> q;
    Qualities(p, q);
    CHECK(q.size() == 5);
    if (q.size() == 5) CHECK(q[0] == 144 && q[1] == 360 && q[2] == 480 && q[3] == 720 && q[4] == 1080);

    VPlayer bad;
    CHECK(ParseVPlayer("{\"playabilityStatus\":{\"status\":\"LOGIN_REQUIRED\",\"reason\":\"Sign in\"}}", bad));
    CHECK_EQ(bad.status, "LOGIN_REQUIRED");
    CHECK_EQ(bad.reason, "Sign in");
    CHECK(!PickStreams(bad, 360, 30, v, a));

    // audio-only fallback: 139 when there is no 140
    VPlayer p2;
    CHECK(ParseVPlayer("{\"streamingData\":{\"adaptiveFormats\":["
                       "{\"itag\":134,\"url\":\"u134\",\"mimeType\":\"video/mp4; codecs=\\\"avc1.4d401e\\\"\",\"height\":360,\"fps\":25},"
                       "{\"itag\":139,\"url\":\"u139\",\"mimeType\":\"audio/mp4; codecs=\\\"mp4a.40.5\\\"\"}]}}", p2));
    CHECK(PickStreams(p2, 360, 30, v, a) && a.itag == 139);
}

// Signed-in answers (tools/yt_formats_probe.py --signed-in, 2026-12-14). They are the owner's own
// feeds, so the checks are about shape, not titles.
static void CheckFeed(const char* name, size_t n, bool cont, VKind kind, bool withChannel) {
    VFeed f;
    CHECK(ParseVFeed(ReadFile(name), f));
    if (f.items.size() != n) printf("  %s: %d items\n", name, (int)f.items.size());
    CHECK(f.items.size() == n);
    CHECK(f.cont.empty() != cont);
    size_t bad = 0, nUp = 0, nNoAv = 0;
    for (size_t i = 0; i < f.items.size(); i++) {
        const VItem& it = f.items[i];
        if (it.id.empty() || it.title.empty() || it.thumb.empty()) bad++;
        else if (kind != VKOther && it.kind != kind) bad++;
        else if (withChannel && (it.channel.empty() || it.channelId.empty())) bad++;
        else if (it.kind == VKVideo && (it.meta.empty() || (!it.live && !it.upcoming && it.durSecs <= 0))) bad++;
        if (it.upcoming) nUp++;
        // playlist rows (Watch later) carry no channel picture; the app draws the initial instead
        if (withChannel && it.kind == VKVideo && !Has(it.avatar, "https://") &&
            !Has(Str(name), "watch_later")) nNoAv++;
    }
    if (nNoAv) printf("  %s: %d videos without a channel picture\n", name, (int)nNoAv);
    CHECK(nNoAv == 0);
    if (bad) printf("  %s: %d items incomplete\n", name, (int)bad);
    CHECK(bad == 0);
    if (!strcmp(name, "fixtures_signed_in/subscriptions.json")) CHECK(nUp == 3);   // three premieres
}

// The signed-in answers are the user's own feeds: kept on the PC, not in the repo. Skipped when absent.
static void TestSignedIn() {
    FILE* probe = fopen("data/fixtures_signed_in/home.json", "rb");
    if (!probe) { printf("  signed-in fixtures absent: skipped\n"); return; }
    fclose(probe);
    CheckFeed("fixtures_signed_in/home.json", 22, true, VKOther, false);     // 21 videos + 1 mix; Shorts skipped
    CheckFeed("fixtures_signed_in/subscriptions.json", 97, true, VKVideo, true);
    CheckFeed("fixtures_signed_in/history.json", 30, true, VKVideo, true);
    CheckFeed("fixtures_signed_in/liked.json", 100, true, VKVideo, true);   // continuationItemViewModel
    CheckFeed("fixtures_signed_in/watch_later.json", 12, false, VKVideo, true);
    CheckFeed("fixtures_signed_in/playlists.json", 14, false, VKPlaylist, false);
    CheckFeed("fixtures_signed_in/channels.json", 99, true, VKChannel, false);
    VWatch w;
    CHECK(ParseVWatch(ReadFile("fixtures_signed_in/next.json"), w));
    CHECK(!w.title.empty() && !w.channelId.empty() && !w.likes.empty());
    CHECK(w.likeStatus == 0);                                              // INDIFFERENT
    CHECK(w.subscribed == 0);
    CHECK(w.related.size() == 21 && !w.relatedCont.empty() && !w.commentsCont.empty());
}

int main() {
    TestText();
    TestRequests();
    TestSearch();
    TestSuggest();
    TestWatch();
    TestComments();
    TestChannel();
    TestPlaylist();
    TestPlayer();
    TestSignedIn();
    TEST_DONE("ytv");
}
