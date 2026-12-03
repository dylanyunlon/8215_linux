#!/bin/bash
set -eu
MODE=${1:-list}
D=${2:-/work2/tanyunlong/dylan/AC8215_DA}
O=${3:-/tmp/da_delta}
SINCE=${SINCE:-2026-10-27}
[ -d "$D/source" ] && [ -d "$D/buildroot" ] || { echo "not a DA tree: $D"; exit 1; }
case "$MODE" in list|pack) ;; *) echo "usage: $0 list|pack [tree] [outdir]"; exit 2;; esac

rm -rf "$O"; mkdir -p "$O"
cd "$D"
find . \( -path ./out -o -path ./release_images -o -path ./dl -o -path '*/.git' \
          -o -name '*.o' -o -name '*.a' -o -name '*.so' -o -name '*.so.*' -o -name '*.d' \
          -o -name '~$*' -o -name '*.docx' -o -name '*.pdf' -o -name '*.log' \) -prune \
       -o -type f -newermt "$SINCE" -print | sed 's#^\./##' | LC_ALL=C sort > "$O/changed.txt"
find . -path ./out -prune -o -path ./release_images -prune -o -type f \
       \( -name '*.orig' -o -name '*.orig_*' -o -name '*.diag' -o -name '*.bak' \) -print \
       | sed 's#^\./##' | LC_ALL=C sort > "$O/backups.txt"
grep -vxF -f "$O/backups.txt" "$O/changed.txt" > "$O/changed.tmp" || true; mv "$O/changed.tmp" "$O/changed.txt"

DL=$(sed -n 's/^BR2_DL_DIR="\(.*\)"$/\1/p' out/.config 2>/dev/null | head -1)
DL=${DL//\$(TOPDIR)/$D/buildroot}
VER=$(sed -n 's/^FFMPEG_VERSION = //p' buildroot/package/ffmpeg/ffmpeg.mk)
TB=""
for c in "$DL" "$D/dl" "$D/buildroot/dl" /work2/tanyunlong/buildroot/dl; do
  [ -n "$c" ] && [ -f "$c/ffmpeg-$VER.tar.xz" ] && { TB="$c/ffmpeg-$VER.tar.xz"; break; }
done
WANT=$(awk '$1=="sha256" && $3=="ffmpeg-'"$VER"'.tar.xz"{print $2}' buildroot/package/ffmpeg/ffmpeg.hash)
GOT=""; [ -n "$TB" ] && GOT=$(sha256sum "$TB" | cut -d' ' -f1)

{
  echo "tree:      $D"
  echo "since:     $SINCE"
  echo "changed:   $(wc -l < "$O/changed.txt") files"
  echo "backups:   $(wc -l < "$O/backups.txt") files"
  echo "ffmpeg:    ${VER} ${TB:-NOT FOUND}"
  echo "sha256:    $( [ -n "$GOT" ] && [ "$GOT" = "$WANT" ] && echo "match $WANT" || echo "MISMATCH got=${GOT:-none} want=$WANT")"
  echo
  echo "by directory (depth 4):"
  awk -F/ '{p=$1; for(i=2;i<=4&&i<NF;i++) p=p"/"$i; print p}' "$O/changed.txt" | sort | uniq -c | sort -rn | head -60
  echo
  echo "backup files:"
  cat "$O/backups.txt"
} | tee "$O/SUMMARY.txt"

[ "$MODE" = pack ] || exit 0
[ -n "$GOT" ] && [ "$GOT" = "$WANT" ] || { echo "refusing to pack: ffmpeg tarball missing or hash mismatch"; exit 1; }
mkdir -p "$O/tree" "$O/dl"
tar -C "$D" -cf - -T "$O/changed.txt" | tar -C "$O/tree" -xpf -
while read -r b; do
  [ -f "$D/$b" ] && mkdir -p "$O/orig/$(dirname "$b")" && cp -p "$D/$b" "$O/orig/$b"
done < "$O/backups.txt"
cp -p "$TB" "$O/dl/"
(cd "$O" && find tree orig dl -type f -exec md5sum {} + | LC_ALL=C sort -k2 > MD5SUMS)
tar -C "$(dirname "$O")" -czf "$O.tgz" "$(basename "$O")"
ls -l "$O.tgz"; md5sum "$O.tgz"
