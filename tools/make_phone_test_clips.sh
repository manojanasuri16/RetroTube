#!/bin/sh
# RetroTube: test clips for the Nokia 808's video decoder (run on the PC, needs ffmpeg).
# Synthetic clips with YouTube-like codecs, sizes and bitrates, plus the container
# variants the app could feed the player (plain MP4, fragmented MP4, MPEG-TS, 3GP).
#   sh make_phone_test_clips.sh [probe_out]   # probe_out: optional, remuxes real YouTube downloads too
# Copy the folder rt_clips/ to E:\Videos\rt_clips\ (symdb push or USB) and follow TEST-FORMATS.md.
set -e
OUT=rt_clips
mkdir -p "$OUT"
SRC="-f lavfi -i testsrc2=size=1920x1080:rate=30 -f lavfi -i sine=frequency=440:sample_rate=44100"
A="-c:a aac -b:a 128k -ac 2 -ar 44100"
clip() { # name size profile level bitrate fps [extra]
  n=$1 s=$2 p=$3 l=$4 b=$5 r=$6; shift 6
  ffmpeg -y -loglevel error $SRC -t 60 -vf "scale=$s,fps=$r" -c:v libx264 -profile:v $p -level $l \
    -b:v $b -maxrate $b -bufsize $b -pix_fmt yuv420p $A -movflags +faststart "$@" "$OUT/$n.mp4"
  echo "made $OUT/$n.mp4"
}
# itag 18 look-alike and the adaptive H.264 ladder (YouTube: 134 Main 360p, 135 Main 480p, 136 Main/High 720p)
clip a1_360p_base_500k   640x360  baseline 3.0 500k  30
clip a2_360p_main_700k   640x360  main     3.0 700k  30
clip a3_480p_main_1200k  854x480  main     3.1 1200k 30
clip a4_720p_main_2000k  1280x720 main     3.1 2000k 30
clip a5_720p_high_2500k  1280x720 high     3.1 2500k 30
clip a6_720p_main_60fps  1280x720 main     3.2 3500k 60
clip a7_1080p_high_4000k 1920x1080 high    4.0 4000k 30
# containers: fragmented MP4 (what the adaptive streams are), MPEG-TS (HLS segments), 3GP
ffmpeg -y -loglevel error -i "$OUT/a2_360p_main_700k.mp4" -c copy -movflags +frag_keyframe+empty_moov+default_base_moof "$OUT/b1_360p_fragmented.mp4"
ffmpeg -y -loglevel error -i "$OUT/a2_360p_main_700k.mp4" -c copy -bsf:v h264_mp4toannexb -f mpegts "$OUT/b2_360p.ts"
ffmpeg -y -loglevel error -i "$OUT/a1_360p_base_500k.mp4" -c copy -f 3gp "$OUT/b3_360p_base.3gp"
# moov at the end (not faststart): tells whether the player needs the index first
ffmpeg -y -loglevel error -i "$OUT/a2_360p_main_700k.mp4" -c copy "$OUT/b4_360p_moov_at_end.mp4"
# real YouTube files saved by yt_formats_probe.py --download (itag 18, 134+140, 135+140, 136+140)
if [ -n "$1" ] && [ -d "$1" ]; then
  for f in "$1"/*_itag18.mp4; do [ -e "$f" ] && cp "$f" "$OUT/c0_$(basename "$f")"; done
  for v in 134 135 136; do
    vf=$(ls "$1"/*_itag$v.mp4 2>/dev/null | head -1); af=$(ls "$1"/*_itag140.mp4 "$1"/*_itag140.m4a 2>/dev/null | head -1)
    if [ -n "$vf" ] && [ -n "$af" ]; then
      ffmpeg -y -loglevel error -i "$vf" -i "$af" -map 0:v -map 1:a -c copy -movflags +faststart "$OUT/c_itag${v}_140_remux.mp4"
      echo "made $OUT/c_itag${v}_140_remux.mp4"
    fi
  done
fi
ls -l "$OUT"
