#!/bin/sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-/tmp/videoplayer_tests}
SAMPLES=${SAMPLES:-/tmp/vsamples}
SAN=${SAN:-}
[ -f "$SAMPLES/h264_aac_640x360.mp4" ] || sh "$HERE/make_samples.sh" "$SAMPLES"
rm -rf "$OUT"
make -s -C "$HERE" OUT="$OUT" SAN="$SAN" FFPREFIX="${FFPREFIX:-}" all
export TSAN_OPTIONS="suppressions=$HERE/tsan.supp"
"$OUT/test_hw"
"$OUT/test_probe" "$SAMPLES"
"$OUT/test_convert" 2>/dev/null
if [ -n "${NEON_SSE:-}" ] && [ -f "$NEON_SSE/NEON_2_SSE.h" ]; then
    FFI=${FFPREFIX:+-I$FFPREFIX/include}
    FFL=${FFPREFIX:+-L$FFPREFIX/lib}
    g++ -std=c++14 -O1 -w -DVCONV_TEST_NEON -msse4.1 -I"$NEON_SSE" -I"$HERE" -I"$HERE/.." $FFI \
        "$HERE/test_convert.cpp" "$HERE/../video_convert.cpp" -o "$OUT/test_convert_neon" $FFL -lswscale -lavutil -lm -lpthread
    "$OUT/test_convert_neon" 2>/dev/null
fi
"$OUT/test_soft" "$SAMPLES" 2>/dev/null
[ -z "${FFPREFIX:-}" ] || SAMPLES="$SAMPLES" FFPREFIX="$FFPREFIX" sh "$HERE/cli_smoke.sh"
