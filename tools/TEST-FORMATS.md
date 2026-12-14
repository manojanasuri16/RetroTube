# RetroTube: format checks (before any UI code)

Fill in the result column and send me probe_out/report.md plus this file.
Log any oddity (stutter, A/V drift, error text). All of these use the stock apps, so no RetroTube build is needed.

## 1. On the PC: what YouTube returns (about 2 minutes)
    python3 yt_formats_probe.py --download 18,134,135,136,140 aqz-KE-bpKQ
    python3 yt_formats_probe.py            # the 4 default videos, no downloads
    python3 yt_formats_probe.py --fixtures # full answers of home, search, watch, comments, channel, playlist
Send me probe_out/report.md and the probe_out/fixtures folder (zip it). The fixtures become the host-test data. The report answers: muxed itag 18 present per client? H.264 adaptive itags? HLS variant
codecs and segment container? Do direct URLs answer past the first 1 MB (range test column)?

## 2. On the PC: test clips
    sh make_phone_test_clips.sh probe_out  # needs ffmpeg; ~2 minutes; ~140 MB
    symdb push rt_clips 'E:\Videos\rt_clips'   (or copy over USB mass storage)

## 3. On the 808: play each clip in the stock Videos app (portrait and landscape)
| Clip | Plays? | Smooth? | A/V in sync after 60 s? | Seek works? | Notes |
|---|---|---|---|---|---|
| a1_360p_base_500k.mp4 (itag 18 look-alike) | | | | | |
| a2_360p_main_700k.mp4 (itag 134 look-alike) | | | | | |
| a3_480p_main_1200k.mp4 (itag 135) | | | | | |
| a4_720p_main_2000k.mp4 (itag 136) | | | | | |
| a5_720p_high_2500k.mp4 | | | | | |
| a6_720p_main_60fps.mp4 | | | | | |
| a7_1080p_high_4000k.mp4 | | | | | |
| b1_360p_fragmented.mp4 (fMP4, the DASH layout) | | | | | |
| b2_360p.ts (MPEG-TS, the HLS segment layout) | | | | | |
| b3_360p_base.3gp | | | | | |
| b4_360p_moov_at_end.mp4 | | | | | |
| c0_*_itag18.mp4 (real YouTube file) | | | | | |
| c_itag134/135/136_140_remux.mp4 (real YouTube, remuxed) | | | | | |
The .ts may not show in Videos; open it from the File manager. "Not supported" is a useful answer too.

## 4. On the 808: HTTP progressive streaming in the phone's own player (decides the streaming design)
On the PC, in the folder that holds rt_clips:  python3 -m http.server 8000
On the 808 (same Wi-Fi), in the web browser open http://<PC-IP>:8000/rt_clips/a2_360p_main_700k.mp4
| Check | Result |
|---|---|
| Does playback start before the whole file has arrived (how many seconds after the tap)? | |
| Same with b4_360p_moov_at_end.mp4 (should wait for the whole file, or fail) | |
| Same with b2_360p.ts | |
| Same with b1_360p_fragmented.mp4 | |
The PC is only a test web server here; the app never needs it.

## 5. On the 808: how fast RetroTLS downloads (the real limit for 480p/720p)
In RetroYTM, download one long song (10 minutes or more) over Wi-Fi, then over 3G, and note the start and end
times from E:\retroytmn_log.txt plus the file size. kB/s = size / seconds.
| Network | Size | Seconds | kB/s |
|---|---|---|---|
| Wi-Fi | | | |
| Mobile data | | | |
For reference: 360p itag 18 needs about 65 kB/s, 480p about 150 kB/s, 720p about 250-300 kB/s, plus headroom.

## 6. On the 808: free space
Note free space on E: and F: (Settings > Memory or File manager). A 10-minute 360p video is about 40 MB.

## 7. Signed-in sample answers (sign-in is in v1)

RetroTube signs in the same way as RetroYTM: a cookies.txt exported from your PC browser while you are signed in to www.youtube.com, copied to the phone later as `E:\Data\RetroTube\cookie.txt`.

1. Export the youtube.com cookies (Netscape cookies.txt format) from a browser where you are signed in.
2. Run `python3 yt_formats_probe.py --signed-in cookies.txt`
3. Check that README.txt in `probe_out/fixtures_signed_in/` says "signed in" on each line.
4. Look the files over (they hold your own Home, subscriptions and history), zip the folder and send it. The account bar is already removed.

Do not send cookies.txt itself: anyone with it is signed in as you. The probe never prints or saves it.

## 8. On the 808: does it play RetroTube's own joined file? (the most important check)

RetroTube downloads YouTube's separate H.264 video and AAC audio and joins them into one MP4 on the phone. `mp4join` is that same joining code, built for the PC.

1. On the PC: `python3 yt_formats_probe.py --download 134,140 VIDEOID` (pick a video of a few minutes). It saves the two files in `probe_out/`, with `itag134` and `itag140` in their names.
2. Build and run the joiner from the RetroTube folder:
   `g++ -std=gnu++98 -O1 native-app/tools/mp4join.cpp native-app/core/mp4.cpp native-app/core/json.cpp -o mp4join`
   `./mp4join probe_out/<the itag134 file> probe_out/<the itag140 file> joined_360p.mp4`
3. Copy `joined_360p.mp4` to `E:\Videos\` and play it in the stock Videos app, in portrait and landscape. Note: does it play, is the sound in sync, can you seek, does it stutter?
4. If you have time, repeat with `--download 135,140` (480p).
