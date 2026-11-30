#!/bin/bash
set -euo pipefail

BASE=${BASE:-3cc428adf}
HEADREV=${HEADREV:-HEAD}
DEST_HOST=${DEST_HOST:-tanyunlong@127.0.0.1}
DEST_PORT=${DEST_PORT:-17422}
DEST_ROOT=${DEST_ROOT:-/work2/tanyunlong/dylan/AC8215_DA}
DEST_LOCAL=${DEST_LOCAL:-}
APPLY=0
FORCE=0

usage() {
    echo "usage: $0 [--apply] [--force]"
    echo "  run at the repo root; default is a dry run that only classifies files"
    echo "  env: BASE HEADREV DEST_HOST DEST_PORT DEST_ROOT DEST_LOCAL BACKUP_DIR"
    exit 2
}

for a in "$@"; do
    case $a in
        --apply) APPLY=1 ;;
        --force) FORCE=1 ;;
        *) usage ;;
    esac
done

ROOT=${DEST_LOCAL:-$DEST_ROOT}
BACKUP_DIR=${BACKUP_DIR:-$ROOT/..}

run_dest() {
    if [ -n "$DEST_LOCAL" ]; then
        bash -c "cd '$DEST_LOCAL' && $1"
    else
        ssh -p "$DEST_PORT" "$DEST_HOST" "cd '$DEST_ROOT' && $1"
    fi
}

dst_of() {
    case $1 in
        da_tree_126/*) echo "${1#da_tree_126/}" ;;
        *) echo "$1" ;;
    esac
}

blob_md5() {
    git cat-file -e "$1:$2" 2>/dev/null && git show "$1:$2" | md5sum | cut -d' ' -f1 || echo "-"
}

mapfile -t FILES < <(git diff --name-only --diff-filter=AMR "$BASE" "$HEADREV" -- source da_tree_126 ':(exclude)da_tree_126/configs')
[ "${#FILES[@]}" -gt 0 ] || { echo "no files differ between $BASE and $HEADREV"; exit 0; }

DST_LIST=()
for f in "${FILES[@]}"; do DST_LIST+=("$(dst_of "$f")"); done

declare -A DM
while read -r sum path; do
    [ -n "${path:-}" ] && DM["$path"]=$sum
done < <(printf '%s\n' "${DST_LIST[@]}" | run_dest 'xargs -r md5sum -- 2>/dev/null' || true)

NEW=(); UPDATE=(); SAME=(); CONFLICT=()
for f in "${FILES[@]}"; do
    d=$(dst_of "$f")
    head_md=$(blob_md5 "$HEADREV" "$f")
    base_md=$(blob_md5 "$BASE" "$f")
    dest_md=${DM[$d]:-}
    if [ -z "$dest_md" ]; then NEW+=("$f")
    elif [ "$dest_md" = "$head_md" ]; then SAME+=("$f")
    elif [ "$dest_md" = "$base_md" ]; then UPDATE+=("$f")
    else CONFLICT+=("$f")
    fi
done

echo "target: ${DEST_LOCAL:-$DEST_HOST:$DEST_ROOT}"
echo "new on target:            ${#NEW[@]}"
echo "update (target == base):  ${#UPDATE[@]}"
echo "already up to date:       ${#SAME[@]}"
echo "CONFLICT (target differs from base and head): ${#CONFLICT[@]}"
for f in "${CONFLICT[@]}"; do echo "    $f"; done

[ "$APPLY" -eq 1 ] || { echo "dry run only; add --apply to copy"; exit 0; }

if [ "${#CONFLICT[@]}" -gt 0 ] && [ "$FORCE" -ne 1 ]; then
    echo "refusing to apply with conflicts; inspect them or add --force"
    exit 1
fi

SEND=("${NEW[@]}" "${UPDATE[@]}")
[ "$FORCE" -eq 1 ] && SEND+=("${CONFLICT[@]}")
[ "${#SEND[@]}" -gt 0 ] || { echo "nothing to copy"; exit 0; }

for f in "${SEND[@]}"; do
    [ "$(md5sum < "$f" | cut -d' ' -f1)" = "$(blob_md5 "$HEADREV" "$f")" ] || {
        echo "working tree file differs from $HEADREV: $f (run: git checkout $HEADREV -- $f)"; exit 1; }
done

TS=$(date +%m%d_%H%M%S)
BACKUP="$BACKUP_DIR/backup_hcn_music_$TS.tgz"
EXIST=()
for f in "${UPDATE[@]}"; do EXIST+=("$(dst_of "$f")"); done
if [ "$FORCE" -eq 1 ]; then for f in "${CONFLICT[@]}"; do EXIST+=("$(dst_of "$f")"); done; fi
if [ "${#EXIST[@]}" -gt 0 ]; then
    printf '%s\n' "${EXIST[@]}" | run_dest "tar czf '$BACKUP' -T - && echo backup: '$BACKUP'"
fi

tar --transform 's|^da_tree_126/||' -cf - "${SEND[@]}" | run_dest 'tar xf -'

DM=()
declare -A DM2
while read -r sum path; do
    [ -n "${path:-}" ] && DM2["$path"]=$sum
done < <(printf '%s\n' "${SEND[@]}" | while read -r f; do dst_of "$f"; done | run_dest 'xargs -r md5sum -- 2>/dev/null')
bad=0
for f in "${SEND[@]}"; do
    d=$(dst_of "$f")
    [ "${DM2[$d]:-}" = "$(blob_md5 "$HEADREV" "$f")" ] || { echo "VERIFY FAIL: $d"; bad=$((bad+1)); }
done
[ "$bad" -eq 0 ] && echo "copied ${#SEND[@]} files, all md5 verified" || exit 1
