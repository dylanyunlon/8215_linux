#!/bin/sh
set -eu
unset MAKEFLAGS MFLAGS MAKELEVEL MAKEOVERRIDES CC CXX CPP LD AR RANLIB NM STRIP CFLAGS CXXFLAGS CPPFLAGS LDFLAGS
H=$(cd "$(dirname "$0")" && pwd)
TARBALL=${FFMPEG_TARBALL:?FFMPEG_TARBALL is required}
OUT=${FFMPEG_OUT:-$H/prefix}
WORK=${FFMPEG_WORK:-$H/work}
PATCHES=${FFMPEG_PATCHES:-$H/0001-ffmpeg-pthreads.patch}
CROSS=${CROSS_PREFIX:-}
SYSROOT=${SYSROOT_DIR:-}
JOBS=${JOBS:-4}
EXTRA=${FFMPEG_EXTRA:-}
rm -rf "$WORK"
mkdir -p "$WORK" "$OUT"
tar -xf "$TARBALL" -C "$WORK" --strip-components=1
for p in $PATCHES; do
    if patch -p1 -N --dry-run -d "$WORK" < "$p" > /dev/null 2>&1; then
        patch -p1 -d "$WORK" < "$p"
    else
        echo "patch $(basename "$p") does not apply to this FFmpeg, skipped"
    fi
done
OPTS=$(tr '\n' ' ' < "$H/video.options")
if [ -n "$CROSS" ]; then
    TARGET="--enable-cross-compile --cross-prefix=$CROSS --arch=arm --target-os=linux --cpu=cortex-a7 --enable-neon --enable-vfp --extra-libs=-latomic"
    [ -n "$SYSROOT" ] && TARGET="$TARGET --sysroot=$SYSROOT"
else
    TARGET=""
fi
cd "$WORK"
./configure --prefix="$OUT" $OPTS $TARGET $EXTRA
make -j"$JOBS"
make install
