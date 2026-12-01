#!/bin/bash
set -eu
H=$(cd "$(dirname "$0")" && pwd)
V=3.4.5
TB=${1:?usage: $0 <upstream ffmpeg-$V.tar.xz>}
want=$(awk '$1=="sha256" && $3=="ffmpeg-'$V'.tar.xz"{print $2}' "$H/ffmpeg.hash")
[ "$(sha256sum "$TB" | cut -d' ' -f1)" = "$want" ] || { echo "$TB is not the upstream ffmpeg-$V.tar.xz (sha256 mismatch)"; exit 1; }
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
tar -xJf "$TB" -C "$W"
for p in "$H"/0*.patch; do patch -d "$W/ffmpeg-$V" -p1 -s --no-backup-if-mismatch < "$p"; done
diff -r "$W/ffmpeg-$V" "$H/ffmpeg-$V" && echo "ffmpeg-$V/ is exactly upstream $V plus the $(ls "$H"/0*.patch | wc -l) Buildroot patches"
