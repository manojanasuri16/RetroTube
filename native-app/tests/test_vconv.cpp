// Host tests for core/vconv: ytv results -> the ytm structures the app layer shows.
#include "check.h"
#include "../core/vconv.h"
#include <stdio.h>
#include <string.h>

using namespace yt;

static Str ReadFile(const char* name) {
    char path[256];
    sprintf(path, "data/fixtures/%s", name);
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

static void TestItem() {
    VItem v;
    v.kind = VKVideo; v.id = "aqz-KE-bpKQ"; v.title = "Big Buck Bunny"; v.channel = "Blender";
    v.meta = "23M views"; v.badge = "10:35"; v.durSecs = 635; v.thumb = "t";
    Item it = VToItem(v);
    CHECK(it.kind == KVideo);
    CHECK_EQ(it.id, "aqz-KE-bpKQ");
    CHECK_EQ(it.artist, "Blender");
    CHECK_EQ(it.dur, "10:35");
    CHECK(it.durSecs == 635);
    CHECK_EQ(it.sub, "Blender \xC2\xB7 23M views");
    v.upcoming = true;
    it = VToItem(v);
    CHECK_EQ(it.dur, "Upcoming");
    CHECK(it.durSecs == 0);
    CHECK(!Playable(v));
    v.upcoming = false; v.live = true;
    CHECK_EQ(VToItem(v).dur, "LIVE");
    CHECK(Playable(v));

    VItem p;
    p.kind = VKPlaylist; p.id = "PLabc"; p.title = "Games"; p.channel = "Me"; p.badge = "11 videos";
    it = VToItem(p);
    CHECK(it.kind == KPlaylist);
    CHECK_EQ(it.id, "VLPLabc");
    CHECK_EQ(it.plid, "PLabc");
    CHECK_EQ(it.sub, "Me \xC2\xB7 11 videos");

    VItem c;
    c.kind = VKChannel; c.id = "UCx"; c.channelId = "UCx"; c.title = "Blender"; c.meta = "1.2M subscribers";
    it = VToItem(c);
    CHECK(it.kind == KArtist);
    CHECK_EQ(it.id, "UCx");
    CHECK_EQ(it.sub, "1.2M subscribers");
}

static void TestFeed() {
    VFeed f;
    CHECK(ParseVFeed(ReadFile("search.json"), f));
    Shelf s;
    VFeedToShelf(f, "Results", s);
    CHECK(s.list);
    CHECK(s.items.size() > 5);
    CHECK_EQ(s.cont, f.cont);
    size_t bad = 0;
    for (size_t i = 0; i < s.items.size(); i++)
        if (s.items[i].id.empty() || s.items[i].title.empty() || s.items[i].kind == KOther) bad++;
    CHECK(bad == 0);
}

static void TestWatch() {
    VWatch w;
    CHECK(ParseVWatch(ReadFile("next.json"), w));
    Page pg;
    VWatchToPage(w, pg);
    CHECK_EQ(pg.title, w.title);
    CHECK(Has(pg.sub, "Blender") && Has(pg.sub, "views") && Has(pg.sub, "2014"));
    CHECK(Has(pg.thumb, "i.ytimg.com"));
    CHECK(pg.shelves.size() == 1);
    CHECK(pg.shelves[0].items.size() > 5);
    CHECK_EQ(pg.shelves[0].cont, w.relatedCont);
    Lyrics ly;
    VWatchDescription(w, ly);
    CHECK(!ly.synced);
    CHECK(ly.lines.size() > 0);
    CHECK(!ly.lines[0].text.empty());
    CHECK(!ly.lines[ly.lines.size() - 1].text.empty());
    for (size_t i = 1; i < ly.lines.size(); i++)
        CHECK(!(ly.lines[i].text.empty() && ly.lines[i - 1].text.empty()));
    VWatch d;
    d.description = "\n\na\r\n\n\n\nb  \n \n";
    Lyrics l2;
    VWatchDescription(d, l2);
    CHECK(l2.lines.size() == 3);
    if (l2.lines.size() == 3) {
        CHECK_EQ(l2.lines[0].text, "a");
        CHECK(l2.lines[1].text.empty());
        CHECK_EQ(l2.lines[2].text, "b  ");
    }
}

static void TestChannelPlaylist() {
    VChannel ch;
    CHECK(ParseVChannel(ReadFile("channel_videos.json"), ch));
    Page pc;
    VChannelToPage(ch, pc);
    CHECK_EQ(pc.title, "Blender");
    CHECK(Has(pc.sub, "subscribers"));
    CHECK(pc.shelves.size() == 1 && pc.shelves[0].items.size() > 5);
    CHECK(pc.shelves[0].items[0].kind == KVideo);

    VPlaylist p;
    CHECK(ParseVPlaylist(ReadFile("playlist.json"), p));
    Page pp;
    VPlaylistToPage(p, pp);
    CHECK_EQ(pp.title, "Symbian Games");
    CHECK_EQ(pp.plid, p.id);
    CHECK(Has(pp.sub, "Chlorum17"));
    CHECK(!pp.thumb.empty());
    CHECK(pp.shelves.size() == 1 && pp.shelves[0].items.size() > 0);
}

static void TestComments() {
    VComments c;
    CHECK(ParseVComments(ReadFile("comments.json"), c));
    Vec<Item> items;
    VCommentsToItems(c, items);
    CHECK(items.size() == c.items.size() && items.size() > 0);
    if (items.size()) {
        CHECK(!items[0].title.empty());
        CHECK(!items[0].sub.empty());
    }
}

int main() {
    TestItem();
    TestFeed();
    TestWatch();
    TestChannelPlaylist();
    TestComments();
    TEST_DONE("vconv");
}
