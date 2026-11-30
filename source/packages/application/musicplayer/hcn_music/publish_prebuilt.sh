#!/bin/bash
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
LIB=${1:-$HERE/libhcn_music.so}
DEST=$HERE/prebuilt/lib
[ -f "$LIB" ] || { echo "missing $LIB (build first: make check)"; exit 1; }
mkdir -p "$DEST"
cp -f "$LIB" "$DEST/libhcn_music.so"
REV=${GIT_REV:-$(git -C "$HERE" rev-parse --short HEAD 2>/dev/null || echo unknown)}
if git -C "$HERE" rev-parse --git-dir >/dev/null 2>&1; then
    DIRTY=$(git -C "$HERE" status --porcelain -- . 2>/dev/null | grep -v '^?? prebuilt/' | wc -l)
else
    DIRTY=n/a
fi
{
    echo "file:      libhcn_music.so"
    echo "md5:       $(md5sum "$DEST/libhcn_music.so" | cut -d' ' -f1)"
    echo "sha256:    $(sha256sum "$DEST/libhcn_music.so" | cut -d' ' -f1)"
    echo "size:      $(stat -c %s "$DEST/libhcn_music.so")"
    echo "built:     $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "git:       $REV (uncommitted changes in package: $DIRTY)"
    echo "abi:       $(grep -oE 'HCN_MUSIC_ABI_VERSION [0-9]+' "$HERE/include/hcn_music.h" | awk '{print $2}')"
    echo "type:      $(file -b "$DEST/libhcn_music.so" 2>/dev/null || echo unknown)"
    echo "needed:    $(readelf -d "$DEST/libhcn_music.so" 2>/dev/null | awk '/NEEDED/ {gsub(/[\[\]]/,"",$5); printf "%s ", $5}')"
} > "$HERE/prebuilt/MANIFEST.txt"
cat "$HERE/prebuilt/MANIFEST.txt"
