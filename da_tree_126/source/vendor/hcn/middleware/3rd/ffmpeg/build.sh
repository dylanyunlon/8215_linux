#!/bin/bash
set -eu
H=$(cd "$(dirname "$0")" && pwd)
DA=${1:?usage: $0 <DA tree that already has out/.config>}
R=$DA/buildroot/package/ffmpeg
for f in ffmpeg.mk Config.in; do
  cmp -s "$H/$f" "$R/$f" || { echo "$R/$f differs from $H/$f"; exit 1; }
done
diff <(grep -E '^BR2_PACKAGE_FFMPEG(=|_[A-Z]+=)' "$DA/out/.config" | sort) <(sort "$H/CONFIG.txt") || { echo "out/.config FFmpeg options differ from CONFIG.txt (lines above)"; exit 1; }
make -C "$DA/out" ffmpeg-dirclean ffmpeg FFMPEG_OVERRIDE_SRCDIR="$H/ffmpeg-3.4.5"
T=$(ls -d "$DA"/out/target/*/usr/lib 2>/dev/null | head -1); [ -n "$T" ] || T=$DA/out/target/usr/lib
for l in libavcodec.so.57 libavformat.so.57 libavutil.so.55 libswresample.so.2; do
  a=$(md5sum < "$T/$l" | cut -c1-32); b=$(awk -v n="$l" '$1=="file:" && $2==n {f=1} f && $1=="md5:" {print $2; exit}' "$H/../../hal/music/MANIFEST.txt")
  printf '%-20s built %s  shipped %s  %s\n' "$l" "$a" "${b:-none}" "$([ "$a" = "$b" ] && echo same || echo DIFFERENT)"
done
