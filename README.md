# RetroTube

A native YouTube client for the Nokia 808 PureView (Symbian Belle, 360x640 touch), written in
Avkon C++98 and built with the S60 3.2 SDK (CSL GCCE, gcce urel). No Python, no relay server,
no PC needed at run time.

Status: 0.2.0. 0.1.0 ran on the 808 (search and watching). 0.2.0 streams: a video starts
after a few seconds of data while the rest loads, the seek bar works while playing, the Explore
tab loads big subscription feeds, and the app shows video things only (no music sections).
0.2.0 has not been built or run on the phone yet. The phone test list is `native-app/TEST.md`.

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
- That the UID 0xE7A3D509 is free in UIDS.md of the owner's other apps.
- `tests/mp4_check.sh` passes with ffmpeg 6.1.1 but reports "decoded frames differ" with the
  ffmpeg on the owner's PC (likely a decoder version difference; the phone test is what counts).

Known gaps in 0.2.0: list thumbnails are square crops, Home has no topic chips, comments
show without replies, a streamed video is not kept in the cache (only Download video keeps it),
browse requests have no field mask yet.
