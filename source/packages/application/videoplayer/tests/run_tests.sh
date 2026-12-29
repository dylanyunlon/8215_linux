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
"$OUT/test_soft" "$SAMPLES" 2>/dev/null
[ -z "${FFPREFIX:-}" ] || SAMPLES="$SAMPLES" FFPREFIX="$FFPREFIX" sh "$HERE/cli_smoke.sh"
