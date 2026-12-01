#!/bin/bash
set -e
MW=${1:?usage: $0 <middleware clone> <libmusicplayer.so> [other engine .so ...]}
shift
[ "$#" -ge 1 ] || { echo "give at least libmusicplayer.so"; exit 1; }
[ -f "$MW/hal/music/hal_music_engine.h" ] || { echo "not a middleware clone with hal_music: $MW"; exit 1; }
command -v readelf >/dev/null || { echo "readelf is required"; exit 1; }

DST="$MW/hal/music"
HAVE_MP=0
PUBLISHED=""
for so in "$@"; do
    [ -f "$so" ] || { echo "not found: $so"; exit 1; }
    base=$(basename "$so")
    PUBLISHED="$PUBLISHED $base"
    if [ "$base" = "libmusicplayer.so" ]; then HAVE_MP=1; fi
    machine=$(readelf -h "$so" | awk -F: '/Machine/{gsub(/^ +/,"",$2); print $2}')
    case "$machine" in
        ARM*) ;;
        *) if [ -z "$ALLOW_ANY_ARCH" ]; then echo "$base is not an ARM library (Machine: $machine). Set ALLOW_ANY_ARCH=1 only for tests."; exit 1; fi ;;
    esac
done
[ "$HAVE_MP" -eq 1 ] || { echo "libmusicplayer.so is not among the given files"; exit 1; }

is_system() {
    case "$1" in
        libc.so*|libm.so*|libpthread.so*|libdl.so*|librt.so*|libutil.so*|libresolv.so*|ld-musl-*|ld-linux*) return 0 ;;
    esac
    return 1
}
for so in "$@"; do
    base=$(basename "$so")
    for dep in $(readelf -d "$so" | awk '/NEEDED/{gsub(/[\[\]]/,"",$5); print $5}'); do
        if is_system "$dep"; then
            continue
        fi
        case " $PUBLISHED " in
            *" $dep "*) ;;
            *) echo "$base needs $dep, which is not among the published files; publish the full dependency set from the same build (see collect_engine_libs.py)"; exit 1 ;;
        esac
    done
done

MP=""
for so in "$@"; do
    if [ "$(basename "$so")" = "libmusicplayer.so" ]; then
        MP="$so"
    fi
done
NEED=$(grep -oE '\b(music_[a-z0-9_]+)\(' "$MW/hal/music/hal_music_engine.h" | tr -d '(' | sort -u)
HAVE=$(readelf --dyn-syms -W "$MP" | awk '$7 != "UND" && $8 != "" {print $8}' | sed 's/@.*//' | sort -u)
MISSING=$(comm -23 <(echo "$NEED") <(echo "$HAVE"))
if [ -n "$MISSING" ]; then
    echo "libmusicplayer.so does not export what hal_music needs:"
    echo "$MISSING" | sed 's/^/  /'
    exit 1
fi

for so in "$@"; do cp -p "$so" "$DST/$(basename "$so")"; done
{
    echo "contract: hal_music_engine.h md5 $(md5sum "$DST/hal_music_engine.h" | awk '{print $1}')"
    echo "exports:  $(echo "$NEED" | wc -l) of $(echo "$NEED" | wc -l) functions required by hal_music_engine.h are exported by libmusicplayer.so"
    echo "date:     $(date +%F)"
    EXT=""
    for so in "$@"; do
        f="$DST/$(basename "$so")"
        echo
        echo "file:     $(basename "$f")"
        echo "size:     $(stat -c %s "$f")"
        echo "md5:      $(md5sum "$f" | awk '{print $1}')"
        echo "machine:  $(readelf -h "$f" | awk -F: '/Machine/{gsub(/^ +/,"",$2); print $2}')"
        echo "needed:   $(readelf -d "$f" | awk '/NEEDED/{gsub(/[\[\]]/,"",$5); printf "%s ", $5}')"
    done
} > "$DST/MANIFEST.txt"
echo "published to $DST:"
for so in "$@"; do echo "  $(basename "$so")"; done
cat "$DST/MANIFEST.txt"
