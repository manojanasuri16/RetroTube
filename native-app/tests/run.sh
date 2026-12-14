#!/bin/sh
# RetroTube host tests: every tests/test_<module>.cpp is built with g++ -std=gnu++98 -Wall -Wextra
# and run twice, with std::string/vector and with the Symbian build's own containers
# (-DYT_OWN_CONTAINERS). Usage: ./run.sh [module]
cd "$(dirname "$0")"
CXX=${CXX:-g++}
FLAGS="-std=gnu++98 -Wall -Wextra -g -O1 $YT_FLAGS"
OUT=${TMPDIR:-/tmp}/retrotube-tests
mkdir -p "$OUT"
core_for() {   # core sources per test (json.cpp defines yt::Str::npos for own containers)
  case "$1" in
    ytv) echo "../core/json.cpp ../core/ytm.cpp ../core/ytv.cpp" ;;
    vconv) echo "../core/json.cpp ../core/ytm.cpp ../core/ytv.cpp ../core/vconv.cpp" ;;
    hls) echo "../core/hls.cpp ../core/json.cpp" ;;
    mp4) echo "../core/mp4.cpp ../core/json.cpp" ;;
    *) echo "../core/$1.cpp" ;;
  esac
}
fail=0
for t in test_*.cpp; do
  m=${t#test_}; m=${m%.cpp}
  [ -n "$1" ] && [ "$1" != "$m" ] && continue
  for mode in std own; do
    extra=""; [ $mode = own ] && extra="-DYT_OWN_CONTAINERS"
    if ! $CXX $FLAGS $extra "$t" $(core_for "$m") -o "$OUT/$m.$mode" 2>"$OUT/$m.$mode.log"; then
      echo "BUILD FAIL $m ($mode)"; cat "$OUT/$m.$mode.log"; fail=1; continue
    fi
    [ -s "$OUT/$m.$mode.log" ] && { echo "warnings in $m ($mode):"; cat "$OUT/$m.$mode.log"; fail=1; }
    printf '%-4s ' $mode; "$OUT/$m.$mode" || fail=1
  done
done
# decode check of the MP4 joiner with ffmpeg (skipped when ffmpeg is missing)
if [ -z "$1" ] || [ "$1" = mp4 ]; then sh ./mp4_check.sh || fail=1; fi
[ $fail = 0 ] && echo "ALL PASS" || echo "SOME FAILED"
exit $fail
