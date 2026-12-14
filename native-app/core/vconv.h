// RetroTube core: turns ytv results (VItem, VFeed, VWatch, VChannel, VPlaylist) into the
// ytm structures (Item, Shelf, Page, Lyrics) that RetroYTM's app layer (service, real_model,
// ui_*) already shows. Portable C++98, no I/O.
//
// Mapping:
//   video    -> KVideo,    id = videoId, artist = channel, dur = "15:08" (or "LIVE"), sub = "channel · meta"
//   playlist -> KPlaylist, id = "VL" + playlistId (browse id), plid = playlistId, sub = "channel · 11 videos"
//   channel  -> KArtist,   id = channelId, sub = "1.2M subscribers"
// Upcoming videos (premieres) get "Upcoming" as dur and are not playable yet (Playable()).
#ifndef YT_VCONV_H
#define YT_VCONV_H
#include "ytv.h"

namespace yt {

extern const char* const kDot;           // " · " (UTF-8)

Item VToItem(const VItem& v);
bool Playable(const VItem& v);           // a video that has started (not upcoming)
// all items of a feed as one vertical list shelf (cont carried over)
void VFeedToShelf(const VFeed& f, const Str& title, Shelf& out);
void VItemsToItems(const Vec<VItem>& in, Vec<Item>& out);
// watch page: title, sub = "channel · views · date", plid = "", thumb = video thumb,
// shelves[0] = "Up next" list (cont = relatedCont)
void VWatchToPage(const VWatch& w, Page& out);
// the description as unsynced "lyrics" lines (the player's text tab); empty lines kept
// as one blank line, never more than one in a row
void VWatchDescription(const VWatch& w, Lyrics& out);
// channel: title, sub = "subs · N videos", thumb = avatar, shelves[0] = "Videos" list
void VChannelToPage(const VChannel& c, Page& out);
// playlist: title, sub = "owner · meta", plid = id, shelves[0] = its videos
void VPlaylistToPage(const VPlaylist& p, Page& out);
// comments as text lines: "author · published" then the text (for a simple list view)
void VCommentsToItems(const VComments& c, Vec<Item>& out);

} // namespace yt
#endif
