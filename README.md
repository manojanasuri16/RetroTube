# RetroTube

A native YouTube client for the Nokia 808 PureView (Symbian Belle, 360x640 touch), written in
Avkon C++98 and built with the S60 3.2 SDK (CSL GCCE, gcce urel). No Python, no relay server,
no PC needed at run time.

Status: work in progress. The portable core (core/) and its host tests are done; the Symbian
app (symbian/) starts from RetroYTM's native app and is being turned into RetroTube.

- `native-app/core/` portable C++98: JSON, InnerTube requests and parsers (`ytv`), the
  fragmented-MP4 H.264 + AAC joiner (`mp4`), plus RetroYTM's `ytm`, `hls`, `id3`, `translit`.
- `native-app/tests/` host tests: `cd native-app/tests && sh run.sh` (g++ -std=gnu++98 -Wall).
- `native-app/tools/mp4join.cpp` the joiner as a PC command-line tool.
- `tools/` the PC format probe (`yt_formats_probe.py`) and the phone format checks (`TEST-FORMATS.md`).

The signed-in test answers are the owner's own feeds and are not committed; their tests skip
when `native-app/tests/data/fixtures_signed_in/` is absent.

The S60 SDK is not part of this repository (licence).
