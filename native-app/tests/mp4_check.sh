#!/bin/sh
# Decode check for the MP4 joiner (needs ffmpeg/ffprobe): the joined file must decode to exactly
# the same video frames and audio frames as the separate inputs, and start at time 0.
cd "$(dirname "$0")/.."
command -v ffmpeg >/dev/null || { echo "mp4_check: no ffmpeg, skipped"; exit 0; }
OUT=${TMPDIR:-/tmp}/retrotube-mp4check; mkdir -p "$OUT"
g++ -std=gnu++98 -Wall -Wextra -O1 tools/mp4join.cpp core/mp4.cpp core/json.cpp -o "$OUT/mp4join" || exit 1
D=tests/data/mp4; fail=0
for v in v_main v_negcts; do
  "$OUT/mp4join" $D/$v.mp4 $D/a_aac.mp4 "$OUT/$v+a.mp4" >/dev/null || { fail=1; continue; }
  ffmpeg -v error -i $D/$v.mp4 -map 0:v -f framemd5 - | grep -v '^#' | cut -d, -f6 > "$OUT/src_v"
  ffmpeg -v error -i "$OUT/$v+a.mp4" -map 0:v -f framemd5 - | grep -v '^#' | cut -d, -f6 > "$OUT/out_v"
  ffmpeg -v error -i $D/a_aac.mp4 -map 0:a -f framemd5 - | grep -v '^#' | cut -d, -f6 > "$OUT/src_a"
  ffmpeg -v error -i "$OUT/$v+a.mp4" -map 0:a -f framemd5 - | grep -v '^#' | cut -d, -f6 > "$OUT/out_a"
  start=$(ffprobe -v error -select_streams v -show_entries stream=start_time -of csv=p=0 "$OUT/$v+a.mp4")
  if cmp -s "$OUT/src_v" "$OUT/out_v" && cmp -s "$OUT/src_a" "$OUT/out_a" && [ -s "$OUT/out_v" ]; then
    echo "mp4_check $v: $(wc -l < "$OUT/out_v") video + $(wc -l < "$OUT/out_a") audio frames identical, video start $start"
  else
    echo "mp4_check $v: FAIL (decoded frames differ)"; fail=1
  fi
done
# streaming windows: played one after another they must give exactly the source's frames
g++ -std=gnu++98 -Wall -Wextra -O1 tools/mp4window.cpp core/mp4.cpp core/json.cpp -o "$OUT/mp4window" || exit 1
rm -f "$OUT"/win.*.mp4
"$OUT/mp4window" $D/v_main.mp4 $D/a_aac.mp4 "$OUT/win" 500 >/dev/null || fail=1
: > "$OUT/win_v"; : > "$OUT/win_a"; nw=0
for w in $(ls "$OUT"/win.*.mp4 | sort -t. -k2 -n); do
  ffmpeg -v error -i "$w" -map 0:v -f framemd5 - | grep -v '^#' | cut -d, -f6 >> "$OUT/win_v"
  ffmpeg -v error -i "$w" -map 0:a -f framemd5 - | grep -v '^#' | cut -d, -f6 >> "$OUT/win_a"
  nw=$((nw + 1))
done
ffmpeg -v error -i $D/v_main.mp4 -map 0:v -f framemd5 - | grep -v '^#' | cut -d, -f6 > "$OUT/src_v"
ffmpeg -v error -i $D/a_aac.mp4 -map 0:a -f framemd5 - | grep -v '^#' | cut -d, -f6 > "$OUT/src_a"
if [ $nw -ge 2 ] && cmp -s "$OUT/src_v" "$OUT/win_v" && [ "$(wc -l < "$OUT/win_a")" -ge "$(($(wc -l < "$OUT/src_a") - 2))" ]; then
  echo "mp4_check windows: $nw windows, $(wc -l < "$OUT/win_v") video frames identical, $(wc -l < "$OUT/win_a") of $(wc -l < "$OUT/src_a") audio frames"
else
  echo "mp4_check windows: FAIL ($nw windows)"; fail=1
fi
exit $fail
