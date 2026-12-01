#!/bin/bash
set -eu
H=$(cd "$(dirname "$0")" && pwd)
DA=${1:?usage: $0 <DA tree with out/.config> <middleware dir>}
MW=${2:?usage: $0 <DA tree with out/.config> <middleware dir>}
V=3.4.5
R=$DA/buildroot/package/ffmpeg
for f in ffmpeg.mk ffmpeg.hash Config.in 0001-ffmpeg-pthreads.patch 0002-libfdk-aacenc-Fix-building-with-libfdk-aac-v2.patch 0003-libfdk-aac-Consistently-use-a-proper-version-check-m.patch 0004-libfdk-aac-Don-t-use-defined-in-a-define.patch; do
  cmp -s "$H/$f" "$R/$f" || { echo "$R/$f differs from $H/$f"; exit 1; }
done
TB=$DA/buildroot/dl/ffmpeg/ffmpeg-$V.tar.xz
want=$(awk '$1=="sha256" && $3=="ffmpeg-'$V'.tar.xz"{print $2}' "$H/ffmpeg.hash")
[ -f "$TB" ] && [ "$(sha256sum "$TB" | cut -d' ' -f1)" = "$want" ] || { echo "$TB missing or not upstream (install it with tools/dev/apply_da_music.sh)"; exit 1; }
diff <(grep -E '^BR2_PACKAGE_FFMPEG(=|_[A-Z]+=)' "$DA/out/.config" | sort) <(sort "$H/CONFIG.txt") || { echo "out/.config FFmpeg options differ from CONFIG.txt (lines above)"; exit 1; }
make -C "$DA/out" ffmpeg-dirclean ffmpeg
L=$(ls -d "$DA"/out/target/*/usr/lib 2>/dev/null | head -1); [ -n "$L" ] || L=$DA/out/target/usr/lib
for l in libavcodec.so.57 libavformat.so.57 libavutil.so.55 libswresample.so.2; do
  a=$(md5sum < "$L/$l" | cut -c1-32); b=$(awk -v n="$l" '$1=="file:" && $2==n {f=1} f && $1=="md5:" {print $2; exit}' "$MW/hal/music/MANIFEST.txt")
  printf '%-20s built %s  shipped %s  %s\n' "$l" "$a" "${b:-none}" "$([ "$a" = "$b" ] && echo same || echo DIFFERENT)"
done
I=$DA/out/staging/usr/include
for d in libavcodec libavformat libavutil libswresample; do
  diff -rq "$I/$d" "$MW/hal/music/ffmpeg/include/$d" >/dev/null && echo "include/$d same" || echo "include/$d DIFFERENT"
done
