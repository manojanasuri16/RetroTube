// See vconv.h
#include "vconv.h"

namespace yt {

const char* const kDot = " \xC2\xB7 ";

static void Join(Str& a, const Str& b)
{
    if (b.empty()) return;
    if (!a.empty()) a += kDot;
    a += b;
}

bool Playable(const VItem& v) { return v.kind == VKVideo && !v.upcoming && !v.id.empty(); }

Item VToItem(const VItem& v)
{
    Item it;
    it.title = v.title;
    it.thumb = v.thumb;
    it.avatar = v.avatar;
    it.artist = v.channel;
    switch (v.kind) {
    case VKVideo:
        it.kind = KVideo;
        it.id = v.id;
        if (v.upcoming) it.dur = "Upcoming";
        else if (v.live) it.dur = "LIVE";
        else if (v.durSecs > 0) it.dur = v.badge;
        it.durSecs = v.upcoming || v.live ? 0 : v.durSecs;
        Join(it.sub, v.channel);
        Join(it.sub, v.meta);
        break;
    case VKPlaylist:
        it.kind = KPlaylist;
        it.plid = v.id;
        it.id = (v.id.size() > 2 && v.id.substr(0, 2) == "VL") ? v.id : Str("VL") + v.id;
        Join(it.sub, v.channel);
        Join(it.sub, v.badge.empty() ? v.meta : v.badge);
        break;
    case VKChannel:
        it.kind = KArtist;
        it.id = v.channelId.empty() ? v.id : v.channelId;
        it.artist = v.title;
        Join(it.sub, v.meta);
        break;
    default:
        it.kind = KOther;
        it.id = v.id;
        it.sub = v.meta;
        break;
    }
    return it;
}

void VItemsToItems(const Vec<VItem>& in, Vec<Item>& out)
{
    for (size_t i = 0; i < in.size(); i++) {
        if (in[i].kind == VKOther || in[i].id.empty()) continue;
        out.push_back(VToItem(in[i]));
    }
}

void VFeedToShelf(const VFeed& f, const Str& title, Shelf& out)
{
    out.title = title;
    out.list = true;
    out.cont = f.cont;
    out.contNew = true;
    VItemsToItems(f.items, out.items);
}

void VWatchToPage(const VWatch& w, Page& out)
{
    out.title = w.title;
    out.sub = Str();
    Join(out.sub, w.channel);
    Join(out.sub, w.views);
    Join(out.sub, w.date);
    out.thumb = w.id.empty() ? Str() : VideoThumb(w.id);
    out.plid = Str();
    Shelf s;
    s.title = "Up next";
    s.list = true;
    s.cont = w.relatedCont;
    s.contNew = true;
    VItemsToItems(w.related, s.items);
    out.shelves.push_back(s);
}

void VWatchDescription(const VWatch& w, Lyrics& out)
{
    out.synced = false;
    const Str& d = w.description;
    size_t p = 0;
    bool lastBlank = true;
    while (p <= d.size()) {
        size_t e = d.find('\n', p);
        if (e == Str::npos) e = d.size();
        Str line = d.substr(p, e - p);
        if (!line.empty() && line[line.size() - 1] == '\r') line = line.substr(0, line.size() - 1);
        bool blank = true;
        for (size_t i = 0; i < line.size(); i++) if (line[i] != ' ' && line[i] != '\t') { blank = false; break; }
        if (!blank || !lastBlank) {
            LyricLine l;
            l.ms = 0;
            l.text = blank ? Str() : line;
            out.lines.push_back(l);
        }
        lastBlank = blank;
        if (e >= d.size()) break;
        p = e + 1;
    }
    while (out.lines.size() && out.lines[out.lines.size() - 1].text.empty()) out.lines.pop_back();
}

void VChannelToPage(const VChannel& c, Page& out)
{
    out.title = c.title;
    out.sub = Str();
    Join(out.sub, c.subs);
    Join(out.sub, c.videoCount);
    out.thumb = c.avatar;
    out.plid = Str();
    Shelf s;
    VFeedToShelf(c.videos, "Videos", s);
    out.shelves.push_back(s);
}

void VPlaylistToPage(const VPlaylist& p, Page& out)
{
    out.title = p.title;
    out.sub = Str();
    Join(out.sub, p.owner);
    Join(out.sub, p.meta);
    out.plid = p.id;
    out.thumb = Str();
    for (size_t i = 0; i < p.items.items.size(); i++)
        if (!p.items.items[i].thumb.empty()) { out.thumb = p.items.items[i].thumb; break; }
    Shelf s;
    VFeedToShelf(p.items, "", s);
    out.shelves.push_back(s);
}

void VCommentsToItems(const VComments& c, Vec<Item>& out)
{
    for (size_t i = 0; i < c.items.size(); i++) {
        const VComment& v = c.items[i];
        Item it;
        it.kind = KOther;
        it.id = v.id;
        it.title = v.text;
        it.artist = v.author;
        Join(it.sub, v.author);
        Join(it.sub, v.published);
        if (!v.likes.empty()) Join(it.sub, v.likes + " likes");
        if (!v.replies.empty()) Join(it.sub, v.replies);
        out.push_back(it);
    }
}

} // namespace yt
