#!/bin/sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
M=$(cd "$HERE/.." && pwd)
TOP=$(cd "$M/../../.." && pwd)
OUT=${OUT:-/tmp/video_adapter_tests}
SAN=${SAN:-}
SAMPLES=${SAMPLES:-/tmp/vsamples}
CFLAGS="-std=gnu11 -g -O1 -Wall -Wextra -Wno-unused-parameter -pthread $SAN -I$M/include -I$M/video -I$M/tests -I$M/sdk/video/include"
CORE="$M/video/core/media_video.c $M/video/core/media_video_scan.c $M/video/core/media_video_formats.c $M/video/core/media_video_playlist.c"
mkdir -p "$OUT"
cmp -s "$M/sdk/video/include/video_player.h" "$TOP/source/packages/application/videoplayer/video_player.h" || { echo "sdk video_player.h differs from the engine header"; exit 1; }
gcc $CFLAGS "$HERE/test_scan.c" "$M/video/core/media_video_scan.c" "$M/video/core/media_video_formats.c" -o "$OUT/test_scan"
gcc $CFLAGS "$HERE/test_playlist.c" "$M/video/core/media_video_playlist.c" -o "$OUT/test_playlist"
gcc $CFLAGS "$HERE/test_core.c" "$HERE/fake_engine.c" $CORE -o "$OUT/test_core"
gcc $CFLAGS "$HERE/test_api.c" $CORE "$M/video/core/media_video_api.c" "$M/video/platform/media_video_stub.c" -o "$OUT/test_api"
"$OUT/test_scan"
"$OUT/test_playlist"
"$OUT/test_core"
"$OUT/test_api"
if [ -n "${FFPREFIX:-}" ]; then
    V="$TOP/source/packages/application/videoplayer"
    make -s -C "$V" clean >/dev/null 2>&1
    make -s -C "$V" HOST_CHECK=1 CC=g++ CC_C=gcc SYSROOT_DIR=/ TOPDIR="$TOP" FF_PREFIX="$FFPREFIX" libvideoplayer.so >/dev/null 2>&1
    cp "$V/libvideoplayer.so" "$OUT/libvideoplayer.so"
    make -s -C "$V" clean >/dev/null 2>&1
    rm -f "$V"/tests/*.o
    gcc $CFLAGS "$HERE/test_e2e.c" $CORE "$M/video/core/media_video_api.c" "$M/video/platform/media_video_engine.c" -ldl -o "$OUT/test_e2e"
    LD_LIBRARY_PATH="$OUT" "$OUT/test_e2e" "$SAMPLES"
fi
