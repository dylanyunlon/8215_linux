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
LIBS=()
for so in "$@"; do
    case "$(basename "$so")" in
        *.so|*.so.*) LIBS+=("$so") ;;
    esac
done
set -- "${LIBS[@]}"
[ "$#" -ge 1 ] || { echo "no .so files among the arguments"; exit 1; }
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

is_ours() {
    case "$1" in
        libmusicplayer.so|libhcn_music*.so|libffmpeg.so) return 0 ;;
    esac
    return 1
}
REQ=""
if [ -f "$(dirname "$MP")/REQUIRES.txt" ]; then REQ="$(dirname "$MP")/REQUIRES.txt"; fi
SHIP_PKGS=${SHIP_PKGS-}
owner_of() {
    [ -n "$REQ" ] && awk -v n="$1" '$1==n {print $4}' "$REQ"
}
is_shipped_dep() {
    local pkg
    [ -n "$SHIP_PKGS" ] || return 1
    pkg=$(owner_of "$1")
    case " $SHIP_PKGS " in *" $pkg "*) [ -n "$pkg" ] && return 0 ;; esac
    return 1
}
if [ -n "$SHIP_PKGS" ] && [ -z "$REQ" ]; then echo "SHIP_PKGS=$SHIP_PKGS needs REQUIRES.txt next to libmusicplayer.so (from collect_engine_libs.py)"; exit 1; fi
for pkg in $SHIP_PKGS; do
    awk -v p="$pkg" '$4==p {f=1} END {exit !f}' "$REQ" || { echo "no library of package $pkg in REQUIRES.txt"; exit 1; }
done

abi_libc() {
    if readelf -d "$1" | grep -q 'libc\.so\.6'; then
        echo "glibc"
    elif readelf -d "$1" | grep -qE '\[libc\.so\]'; then
        echo "musl"
    else
        echo "unknown"
    fi
}
abi_float() {
    local v
    v=$(readelf -A "$1" 2>/dev/null | awk -F: '/Tag_ABI_VFP_args/{gsub(/^ +/,"",$2); print $2}')
    case "$v" in
        *"VFP registers"*) echo "hard (VFP registers)" ;;
        "") echo "soft or not recorded" ;;
        *) echo "$v" ;;
    esac
}

SHIPPED=""
for so in "$@"; do
    if is_ours "$(basename "$so")" || is_shipped_dep "$(basename "$so")"; then
        cp -p "$so" "$DST/$(basename "$so")"
        SHIPPED="$SHIPPED $(basename "$so")"
    fi
done
{
    echo "contract: hal_music_engine.h md5 $(md5sum "$DST/hal_music_engine.h" | awk '{print $1}')"
    echo "exports:  $(echo "$NEED" | wc -l) of $(echo "$NEED" | wc -l) functions required by hal_music_engine.h are exported by libmusicplayer.so"
    echo "date:     $(date +%F)"
    for name in $SHIPPED; do
        f="$DST/$name"
        echo
        echo "file:     $name"
        echo "size:     $(stat -c %s "$f")"
        echo "md5:      $(md5sum "$f" | awk '{print $1}')"
        echo "machine:  $(readelf -h "$f" | awk -F: '/Machine/{gsub(/^ +/,"",$2); print $2}')"
        echo "libc:     $(abi_libc "$f")"
        echo "float:    $(abi_float "$f")"
        echo "needed:   $(readelf -d "$f" | awk '/NEEDED/{gsub(/[\[\]]/,"",$5); printf "%s ", $5}')"
        if ! is_ours "$name"; then echo "package:  $(owner_of "$name") (not in the original DA image; enable it in the product defconfig or install this copy)"; fi
    done
    echo
    echo "requires (not shipped here; provided by the original DA image, same build as the libraries above):"
    echo "  name | size | md5 | package"
    for so in "$@"; do
        name=$(basename "$so")
        if is_ours "$name" || is_shipped_dep "$name"; then
            continue
        fi
        pkg=""
        if [ -n "$REQ" ]; then
            pkg=$(awk -v n="$name" '$1==n {print $4}' "$REQ")
        fi
        echo "  $name | $(stat -c %s "$so") | $(md5sum "$so" | awk '{print $1}') | ${pkg:-unknown}"
    done
    echo "  (the C library of the image is not listed: libc.so and the loader are part of the board itself)"
    FF="$(dirname "$MP")/FFMPEG.txt"
    if [ -f "$FF" ]; then
        echo
        echo "ffmpeg features the shipped FFmpeg libraries were configured with (BR2_PACKAGE_FFMPEG_* in the product defconfig):"
        sed 's/^/  /' "$FF"
    fi
} > "$DST/MANIFEST.txt"
echo "published to $DST:"
for name in $SHIPPED; do echo "  $name"; done
cat "$DST/MANIFEST.txt"
