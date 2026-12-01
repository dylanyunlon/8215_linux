#!/bin/bash
set -e
SO=${1:?usage: $0 <path to libmusicplayer.so built for the board> [middleware clone, default .]}
MW=${2:-.}
[ -f "$SO" ] || { echo "not found: $SO"; exit 1; }
[ -f "$MW/hal/music/hal_music_engine.h" ] || { echo "not a middleware clone with hal_music: $MW"; exit 1; }
command -v readelf >/dev/null || { echo "readelf is required"; exit 1; }

MACHINE=$(readelf -h "$SO" | awk -F: '/Machine/{gsub(/^ +/,"",$2); print $2}')
case "$MACHINE" in
    ARM*) ;;
    *) if [ -z "$ALLOW_ANY_ARCH" ]; then echo "not an ARM library (Machine: $MACHINE); this is the board library. Set ALLOW_ANY_ARCH=1 only for tests."; exit 1; fi ;;
esac

NEED=$(grep -oE '\b(music_[a-z0-9_]+)\(' "$MW/hal/music/hal_music_engine.h" | tr -d '(' | sort -u)
HAVE=$(readelf --dyn-syms -W "$SO" | awk '$7 != "UND" && $8 != "" {print $8}' | sed 's/@.*//' | sort -u)
MISSING=$(comm -23 <(echo "$NEED") <(echo "$HAVE"))
if [ -n "$MISSING" ]; then
    echo "the library does not export what hal_music needs:"
    echo "$MISSING" | sed 's/^/  /'
    exit 1
fi

DST="$MW/prebuilt/lib"
mkdir -p "$DST"
cp -p "$SO" "$DST/libmusicplayer.so"
{
    echo "file:     libmusicplayer.so"
    echo "size:     $(stat -c %s "$DST/libmusicplayer.so")"
    echo "md5:      $(md5sum "$DST/libmusicplayer.so" | awk '{print $1}')"
    echo "machine:  $MACHINE"
    echo "needed:   $(readelf -d "$DST/libmusicplayer.so" | awk '/NEEDED/{gsub(/[\[\]]/,"",$5); printf "%s ", $5}')"
    echo "exports:  $(echo "$NEED" | wc -l) of $(echo "$NEED" | wc -l) functions required by hal/music/hal_music_engine.h"
    echo "contract: hal_music_engine.h md5 $(md5sum "$MW/hal/music/hal_music_engine.h" | awk '{print $1}')"
    echo "date:     $(date +%F)"
} > "$DST/MANIFEST.txt"
echo "published $DST/libmusicplayer.so"
cat "$DST/MANIFEST.txt"
