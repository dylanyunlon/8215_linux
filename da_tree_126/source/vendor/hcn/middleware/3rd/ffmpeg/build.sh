#!/bin/bash
set -eu
H=$(cd "$(dirname "$0")" && pwd)
DA=${1:?usage: $0 <DA tree that already has out/.config>}
V=3.4.5
R=$DA/buildroot/package/ffmpeg
for f in ffmpeg.mk ffmpeg.hash Config.in 0001-ffmpeg-pthreads.patch 0002-libfdk-aacenc-Fix-building-with-libfdk-aac-v2.patch 0003-libfdk-aac-Consistently-use-a-proper-version-check-m.patch 0004-libfdk-aac-Don-t-use-defined-in-a-define.patch; do
  cmp -s "$H/$f" "$R/$f" || { echo "$R/$f differs from $H/$f"; exit 1; }
done
want=$(awk '$1=="sha256" && $3=="ffmpeg-'$V'.tar.xz"{print $2}' "$H/ffmpeg.hash")
[ "$(sha256sum "$H/ffmpeg-$V.tar.xz" | cut -d' ' -f1)" = "$want" ] || { echo "ffmpeg-$V.tar.xz sha256 mismatch"; exit 1; }
diff <(grep -E '^BR2_PACKAGE_FFMPEG(=|_[A-Z]+=)' "$DA/out/.config" | grep -v ARCH_SUPPORTS | sort) <(sort "$H/CONFIG.txt") || { echo "out/.config FFmpeg options differ from CONFIG.txt (lines above)"; exit 1; }
mkdir -p "$DA/buildroot/dl/ffmpeg"
cp "$H/ffmpeg-$V.tar.xz" "$DA/buildroot/dl/ffmpeg/"
make -C "$DA/out" ffmpeg-dirclean ffmpeg
T=$(ls -d "$DA"/out/target/*/usr/lib 2>/dev/null | head -1); [ -n "$T" ] || T=$DA/out/target/usr/lib
for l in libavcodec.so.57 libavformat.so.57 libavutil.so.55 libswresample.so.2; do
  a=$(md5sum < "$T/$l" | cut -c1-32); b=$(awk -v n="$l" '$1=="file:" && $2==n {f=1} f && $1=="md5:" {print $2; exit}' "$H/../../hal/music/MANIFEST.txt")
  printf '%-20s built %s  shipped %s  %s\n' "$l" "$a" "${b:-none}" "$([ "$a" = "$b" ] && echo same || echo DIFFERENT)"
done
