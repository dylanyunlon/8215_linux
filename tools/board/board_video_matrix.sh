#!/bin/sh
DIR=${1:?usage: board_video_matrix.sh <sample_dir> [auto|hw|soft] [play_seconds]}
MODE=${2:-hw}
SECS=${3:-4}
CLI=${CLI:-/usr/bin/video_app_cli}
OUT=${OUT:-/data/video_matrix_$MODE.tsv}
PLAY_MS=$((SECS * 1000))
MIN_POS=$((PLAY_MS * 60 / 100))

daemon_pid() { pidof mediaplayerserver 2>/dev/null | cut -d' ' -f1; }

printf 'file\tcodec\twidth\theight\tfps\tkbps\tbackend\tverdict\treason\tpos_ms\tframes\tdaemon\n' > "$OUT"
for f in "$DIR"/*; do
    case "$f" in *manifest.tsv) continue ;; esac
    [ -f "$f" ] || continue
    name=$(basename "$f")
    info=$($CLI -i "$f" 2>&1)
    vcodec=$(echo "$info" | sed -n 's/.* video=\([^ ]*\) \([0-9]*\)x\([0-9]*\) fps=\([0-9.]*\) vbr=\([0-9]*\)kbps.*/\1/p')
    w=$(echo "$info" | sed -n 's/.* video=\([^ ]*\) \([0-9]*\)x\([0-9]*\) fps=\([0-9.]*\) vbr=\([0-9]*\)kbps.*/\2/p')
    h=$(echo "$info" | sed -n 's/.* video=\([^ ]*\) \([0-9]*\)x\([0-9]*\) fps=\([0-9.]*\) vbr=\([0-9]*\)kbps.*/\3/p')
    fps=$(echo "$info" | sed -n 's/.* video=\([^ ]*\) \([0-9]*\)x\([0-9]*\) fps=\([0-9.]*\) vbr=\([0-9]*\)kbps.*/\4/p')
    kbps=$(echo "$info" | sed -n 's/.* video=\([^ ]*\) \([0-9]*\)x\([0-9]*\) fps=\([0-9.]*\) vbr=\([0-9]*\)kbps.*/\5/p')
    before=$(daemon_pid)
    res=$($CLI -q -p "$MODE" -t $((PLAY_MS + 8000)) -c "play;sleep $PLAY_MS;status;stop" "$f" 2>&1)
    rc=$?
    after=$(daemon_pid)
    daemon=same
    [ "$before" = "$after" ] || daemon=restarted
    status=$(echo "$res" | grep '^STATUS' | tail -1)
    result=$(echo "$res" | grep '^RESULT' | tail -1)
    backend=$(echo "$result" | sed -n 's/.*backend=\([0-9]*\).*/\1/p')
    reason=$(echo "$res" | grep '^EVENT.*reason=' | tail -1 | sed -n 's/.*reason=\([a-z_]*\).*/\1/p')
    [ -n "$reason" ] || reason=$(echo "$result" | sed -n 's/.*reason=\([a-z_]*\).*/\1/p')
    pos=$(echo "$status" | sed -n 's/.* pos=\([0-9]*\).*/\1/p')
    frames=$(echo "$status" | sed -n 's/.* frames=\([0-9]*\).*/\1/p')
    state=$(echo "$status" | sed -n 's/.* state=\([a-z]*\).*/\1/p')
    verdict=fail
    played=0
    [ "$state" = playing ] && played=1
    [ "$state" = ended ] && played=1
    if [ "$rc" = 0 ] && [ "$played" = 1 ] && [ "${pos:-0}" -ge "$MIN_POS" ] && [ "$daemon" = same ]; then
        verdict=pass
    fi
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$name" "${vcodec:-?}" "${w:-0}" "${h:-0}" "${fps:-0}" "${kbps:-0}" \
        "${backend:-0}" "$verdict" "${reason:-none}" "${pos:-0}" "${frames:-0}" "$daemon" >> "$OUT"
    echo "$verdict $name backend=${backend:-0} reason=${reason:-none} pos=${pos:-0} daemon=$daemon"
    sleep 1
done

echo "== results: $OUT"
awk -F'\t' 'NR>1 && $8=="pass" {
    c=$2; px=$3*$4
    if (px>mp[c]) { mp[c]=px; mw[c]=$3; mh[c]=$4 }
    if ($5+0>mf[c]) mf[c]=$5+0
    if ($6+0>mk[c]) mk[c]=$6+0
    n[c]++
}
NR>1 && $8!="pass" { f[$2]++ }
END {
    for (c in n) printf "SUMMARY codec=%s max_res=%dx%d max_fps=%.2f max_kbps=%d pass=%d fail=%d\n", c, mw[c], mh[c], mf[c], mk[c], n[c], f[c]+0
    for (c in f) if (!(c in n)) printf "SUMMARY codec=%s none_passed fail=%d\n", c, f[c]
}' "$OUT"
