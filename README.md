# RetroTube

A native YouTube client for the Nokia 808 PureView (Symbian Belle, 360x640 touch), written in
Avkon C++98 and built with the S60 3.2 SDK (CSL GCCE, gcce urel). No Python, no relay server,
no PC needed at run time.


Unofficial hobby client for personal use, not made or endorsed by YouTube. It can stop working
when YouTube changes.

## Features

- Home, Subscriptions and You tabs, search with suggestions, channels and playlists, in a layout
  like the Android YouTube app (big 16:9 video cards, round channel pictures).
- Watch screen: the video on top, title and description, channel row with Subscribe, like and
  dislike, comments under the video, Up next with autoplay.
- Streams while it loads and seeks while playing; quality picker (360p first), portrait and full
  screen landscape playback, sound-only background play with the volume keys, sleep timer.
- Downloads videos to the memory card (`F:\YT`).
- Optional sign-in with a `cookie.txt` from your browser for your own feeds.
- Picks a working access point by itself (tries each saved connection in turn).
- Logs to `E:\retrotube_log.txt` to help find problems.

## Requirements and install

- Nokia 808 PureView or another Symbian Belle phone with a 360x640 touch screen. Non-touch
  phones such as the N79 and N82 cannot use it.
- Install `RetroTube-Native-<version>.sis` from the releases page to E:. It is self-signed:
  allow installs of all software in App. mgr. settings.
- Optional sign-in: put your browser's youtube.com cookies in `cookie.txt` (Netscape format)
  in `E:\Data\RetroTube\` on the phone, then You > Sign in. The app never writes the cookie to its log.

## Version history

Status: 0.4.7. 0.1.0 ran on the 808 (search and watching). 0.2.0 streams while it loads and
seeks while playing. 0.3.0 looks like the Android YouTube app: a new icon, big 16:9 video cards
with the channel picture on Home, Subscriptions, search and channels, 16:9 rows in playlists and
the library, round channel pictures, and the Home / Subscriptions / You tabs. 0.4.0 does the same
for the watch screen: the video on top with thin auto-hiding controls and a red seek line, then
the title, views and age (a tap shows the description), the channel row with Subscribe, a row
of round buttons (like / dislike, download, background play, save, quality, sleep timer), the
comments box and Up next with the autoplay switch. Its icon file has a new name so the phone
shows the new icon instead of a cached one. 0.4.1 draws smooth (anti-aliased) circles, rounded
corners and icons, takes video thumbnails from the 480 x 360 picture and scales them smoothly,
and keeps the controls off the video: in portrait they are a row under it, in full screen they
show only while paused (a tap pauses or plays). 0.4.2 gives the portrait video controls more room:
the seek line with the times under it, then a spaced row with a big round play button, back 10 s
and next, drawn with the same smooth painter as the rest of the app. 0.4.3 fixes "No network
connection" on Wi-Fi: when an access point does not start, it tries the next one (the phone's
active connections, the last one that worked, every saved Wi-Fi network, then mobile data),
skips the Easy WLAN search entry, and retries after 20 s instead of 60 s. 0.4.4: the 0.4.2 log
showed the real failure, RConnection::Open returning -4 (no memory) on every request, so the app
now reconnects to the socket server and tries again, and logs the phone's free RAM if it still
fails. 0.4.5: in full screen a tap no longer pauses; it shows the controls over the picture for
4 s while the video plays on (pause is on them, another tap hides them), and the comments open
in the list under the video, with a close button, instead of a separate page that stopped the
video; the comments box shows the count and the first comment once they are loaded. 0.4.6: Home loads by itself at start with cookie.txt
in place (the first page asked for it before the start had read the cookie, so it showed the
sign-in hint until Retry), and when Home fails on a network error it tries again by itself after
8, 16 and 24 s. 0.4.7: new app UID 0xE7A3D50E, because 0xE7A3D509 already belonged to another app
(RetroGallery). Remove RetroTube 0.4.6 or older from the phone before installing 0.4.7.
0.2.0 to 0.4.2 ran on the phone; 0.4.3 to 0.4.6 have not yet. The phone test list is `native-app/TEST.md`.

- `native-app/core/` portable C++98: JSON, InnerTube requests and parsers (`ytv`), the
  fragmented-MP4 H.264 + AAC joiner (`mp4`), plus RetroYTM's `ytm`, `hls`, `id3`, `translit`.
- `native-app/tests/` host tests: `cd native-app/tests && sh run.sh` (g++ -std=gnu++98 -Wall).
- `native-app/tools/mp4join.cpp` the joiner and `mp4window.cpp` the window cutter as PC tools.
- `native-app/symbian/` the app: RetroYTM's native UI, net (RetroTLS), audio player and
  cache, plus `vfetch` (gets a video: /player, then streams it: video and audio range pieces
  side by side, cut into short moov-first MP4 "windows" at keyframes, each played while the
  next one is made; a seek past the downloaded part restarts both streams at the sidx entry.
  Download video still saves one whole MP4), `ui_video` (CVideoPlayerUtility screen, portrait and landscape) and
  `real_model_video` (watch, up next, quality, sound only, downloads, comments, likes).
- `native-app/build.sh` builds and packs `dist/RetroTube-Native-<version>.sis` (self-signed;
  the repo sits next to RetroYTM, retrotls, symbian-sdk and retrosend/tools).
- `tools/` the PC format probe (`yt_formats_probe.py`) and the phone format checks (`TEST-FORMATS.md`).

The signed-in test answers are the owner's own feeds and are not committed; their tests skip
when `native-app/tests/data/fixtures_signed_in/` is absent.

The S60 SDK is not part of this repository (licence).

## Not verified yet

Checked on the 808: a 360p H.264 + AAC pair from the VISIONOS client, joined into one MP4,
plays in sync and seeks in the phone's own Videos app. Everything below still needs the phone:

- CVideoPlayerUtility drawing into an S60 3rd edition app's window on Belle (the graphics
  surfaces of Symbian^3 may need a change if the video area stays black).
- Scaling with SetScaleFactorL, and the landscape switch with SetOrientationL while the main
  view stays behind the video screen.
- Streaming: that the phone's player opens each window quickly enough; expect a short pause
  at each window switch (about every few seconds to minutes, depending on how fast pieces come).
- Download speed of 1 MB `&range=` pieces over RetroTLS, and how long a long video's join takes.
- Memory with a 2 MB+ Subscriptions answer (heap raised to 48 MB, network body cap to 8 MB).
- 480p and 720p playback smoothness; speed control is left out (MMF on S60 3.2 has none).
- The RemCon volume keys reaching the video screen after each re-registration.
- The signed-in requests (Home, Subscriptions, library, like) with a live cookie; the field
  masks were only checked against captured answers.
- `tests/mp4_check.sh` passes with ffmpeg 6.1.1 but reports "decoded frames differ" with the
  ffmpeg on the owner's PC (likely a decoder version difference; the phone test is what counts).

- Memory with many large 16:9 thumbnails (about 250 KB each; at most 12 large ones are kept,
  older ones are decoded again from the cached file).

Known gaps in 0.4.7: Home has no topic chips, the You tab has no history row, Share and Clip
are not on the watch screen, comments
show without replies (the first 20 only, no "more"), tapping the channel on the watch screen still
stops the video (no mini player yet), a streamed video is not kept in the cache (only Download video keeps it),
browse requests have no field mask yet.

## Credit

If you build on this, a link back to this repository is appreciated.

## License

MIT, see `LICENSE`. RetroTube reuses code from RetroYTM and RetroTLS (same author, MIT).
