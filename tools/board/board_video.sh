#!/bin/sh
CLI=${CLI:-/usr/bin/video_app_cli}
LIB=${LIB:-/usr/lib/libvideoplayer.so}
STEP=${1:-check}

daemon_pid() { pidof mediaplayerserver 2>/dev/null | cut -d' ' -f1; }
vdec_count() { dmesg 2>/dev/null | grep -c "vdec power on ok"; }
crash_count() { dmesg 2>/dev/null | grep -c 'process: /usr/bin/mediaplayerserver'; }

dstate() {
    for p in /proc/[0-9]*; do
        for t in $p/task/*; do
            st=$(sed -n 's/^State:[[:space:]]*\(.\).*/\1/p' $t/status 2> /dev/null)
            [ "$st" = D ] && echo "D $(basename $p)/$(basename $t) $(cat $t/comm 2> /dev/null) wchan=$(cat $t/wchan 2> /dev/null)"
        done
    done
}

vlog() {
    dmesg | tail -n 1500 | grep -E 'VDEC|vdec|HEVC|H265|H264|\[Er\]|VOUT|MM\]\[(VDEC|VOUT)' | grep -v aee_dumper | tail -${1:-40}
}

crash() {
    dmesg | sed -n '/aee_dumper/,+30p' | head -${1:-45}
}

do_volume() {
    amixer -c 0 sset 'card Volum' 5 2>&1 | tail -2
}

do_check() {
    echo "== libs and tools"
    ls -l $LIB $CLI 2>&1
    [ -f $LIB ] && md5sum $LIB
    echo "== dependencies"
    for l in libmsdkclient libasound libz; do
        [ -e /usr/lib/$l.so ] || ls /usr/lib/$l.so* > /dev/null 2>&1 && echo "ok   $l" || echo "MISS $l"
    done
    echo "== daemon"
    echo "mediaplayerserver pid=$(daemon_pid) crashes=$(crash_count)"
    echo "== audio"
    amixer -c 0 sget 'card Volum' 2>&1 | tail -3
    echo "== memory"
    free
    echo "== hcn_application"
    echo "pid=$(pidof hcn_application)"
}

do_play() {
    FILE=${2:?usage: board_video.sh play <file> [auto|hw|soft] [seconds]}
    MODE=${3:-auto}
    SECS=${4:-6}
    MID=$((SECS * 1000 / 2))
    HALF=$((SECS * 500))
    LOG=/tmp/video_play.out
    LIMIT=$((SECS + 25))
    P0=$(daemon_pid)
    C0=$(crash_count)
    V0=$(vdec_count)
    echo "== probe"
    $CLI -i "$FILE"
    echo "== play mode=$MODE secs=$SECS limit=${LIMIT}s log=$LOG"
    HCN_VIDEO_TRACE=1 $CLI -p "$MODE" $CLIOPTS -t $((SECS * 1000 + 15000)) -c "play;sleep $HALF;status;pause;sleep 500;status;resume;sleep 500;seek $MID;sleep $HALF;status;stop" "$FILE" > $LOG 2>&1 &
    PID=$!
    i=0
    while kill -0 $PID 2> /dev/null; do
        [ $i -ge $LIMIT ] && break
        sleep 1
        i=$((i + 1))
    done
    if kill -0 $PID 2> /dev/null; then
        echo "WATCHDOG: still running after ${i}s, threads:"
        for t in /proc/$PID/task/*; do
            echo "  $(basename $t) $(cat $t/comm 2> /dev/null) state=$(sed -n 's/^State:[[:space:]]*//p' $t/status 2> /dev/null) wchan=$(cat $t/wchan 2> /dev/null)"
        done
        for t in /proc/$PID/task/*; do cat $t/stack 2> /dev/null | head -5; done
        echo "uninterruptible tasks:"
        dstate | head -30
        kill -9 $PID
        sleep 1
    fi
    grep -E "^(INFO|CHECK|OPEN|EVENT|STATUS|STATS|RESULT|CMD|WATCHDOG|ERROR|HW)" $LOG
    P1=$(daemon_pid)
    C1=$(crash_count)
    if ! grep -q "^RESULT" $LOG; then
        echo "VERDICT: the player process ended without a result, it was killed or crashed"
        tail -n 3 $LOG | cut -c1-160
        echo "kernel hints:"
        dmesg | tail -n 300 | grep -iE "out of memory|oom|killed process|SIG\[|aee: process|lowmemory|below limit" | tail -n 4
    elif grep -q "open=fail" $LOG; then
        echo "VERDICT: refused before playing, $(grep -o 'reason=[a-z_]*' $LOG | tail -1)"
    elif grep -q "reason=video_" $LOG; then
        echo "VERDICT: video decode failed, $(grep -o 'reason=[a-z_]*' $LOG | tail -1)"
    elif grep -q "state=error" $LOG; then
        echo "VERDICT: playback error"
    else
        echo "VERDICT: played"
    fi
    echo "== daemon before=$P0 after=$P1 crashes_before=$C0 crashes_after=$C1"
    [ "$P0" = "$P1" ] && [ "$C0" = "$C1" ] && echo "daemon stable" || echo "DAEMON CHANGED"
    echo "== kernel log (video related)"
    vlog 40
    echo "== load: $(cat /proc/loadavg)"
}

do_switch() {
    FILE=${2:?usage: board_video.sh switch <file> [kill_after_secs] [total_secs]}
    K=${3:-3}
    SECS=${4:-12}
    LOG=/tmp/video_switch.out
    REST=$(((SECS - K) * 1000 - 3000))
    [ $REST -gt 0 ] || REST=1000
    P0=$(daemon_pid)
    echo "== switch file=$FILE kill daemon after ${K}s total ${SECS}s log=$LOG"
    HCN_VIDEO_TRACE=1 $CLI -p auto $CLIOPTS -t $((SECS * 1000 + 15000)) -c "play;status;sleep $((K * 1000 - 200));status;sleep 3200;status;sleep $REST;status;stop" "$FILE" > $LOG 2>&1 &
    PID=$!
    sleep $K
    echo "killing mediaplayerserver pid=$P0 at ${K}s"
    [ -n "$P0" ] && kill -9 $P0
    i=$K
    while kill -0 $PID 2> /dev/null; do
        [ $i -ge $((SECS + 25)) ] && break
        sleep 1
        i=$((i + 1))
    done
    if kill -0 $PID 2> /dev/null; then
        echo "WATCHDOG: still running after ${i}s"
        for t in /proc/$PID/task/*; do
            echo "  $(basename $t) $(cat $t/comm 2> /dev/null) state=$(sed -n 's/^State:[[:space:]]*//p' $t/status 2> /dev/null) wchan=$(cat $t/wchan 2> /dev/null)"
        done
        kill -9 $PID
        sleep 1
    fi
    grep -E "^(OPEN|EVENT|STATUS|STATS|RESULT|CMD status|WATCHDOG|ERROR)" $LOG
    b1=$(grep '^STATUS' $LOG | sed -n 2p | grep -o 'backend=[0-9]' | cut -d= -f2)
    b2=$(grep '^STATUS' $LOG | sed -n 3p | grep -o 'backend=[0-9]' | cut -d= -f2)
    p1=$(grep '^STATUS' $LOG | sed -n 2p | grep -o ' pos=[0-9]*' | cut -d= -f2)
    p2=$(grep '^STATUS' $LOG | sed -n 3p | grep -o ' pos=[0-9]*' | cut -d= -f2)
    s2=$(grep '^STATUS' $LOG | sed -n 3p | grep -o 'state=[a-z]*' | cut -d= -f2)
    echo "before_kill backend=$b1 pos=$p1  after_kill backend=$b2 pos=$p2 state=$s2"
    if [ "$b1" = 1 ] && [ "$b2" = 2 ] && [ "$s2" = playing ] && [ "${p2:-0}" -ge "${p1:-0}" ]; then
        echo "VERDICT: switched from hardware to software and kept the position"
    elif [ "$b1" != 1 ]; then
        echo "VERDICT: did not start in hardware (backend=$b1), pick a file the hardware plays"
    elif [ "$b2" = 1 ]; then
        echo "VERDICT: still hardware after the daemon was killed, the daemon death was not reported"
    else
        echo "VERDICT: no switch, backend=$b2 state=$s2"
    fi
    sleep 2
    echo "== daemon before=$P0 now=$(daemon_pid)"
}

do_batch() {
    DIR=${2:?usage: board_video.sh batch <dir> [auto|hw|soft] [seconds] [glob]}
    MODE=${3:-hw}
    SECS=${4:-4}
    GLOB=${5:-*_30fps.*}
    for f in "$DIR"/$GLOB; do
        [ -f "$f" ] || continue
        echo "### $f"
        sh "$0" play "$f" "$MODE" "$SECS" 2>&1 | grep -E "^(INFO|STATUS|STATS|RESULT|VERDICT|daemon|DAEMON)"
    done
}

do_real() {
    DIR=${2:?usage: board_video.sh real <dir> <ext> [auto|hw|soft] [seconds]}
    EXT=${3:?usage: board_video.sh real <dir> <ext> [auto|hw|soft] [seconds]}
    MODE=${4:-hw}
    SECS=${5:-8}
    for f in "$DIR"/*.$EXT; do
        [ -f "$f" ] || continue
        case "$f" in *_30fps.*) continue ;; esac
        echo "### $f"
        ls -l "$f" | awk '{print "size", $5}'
        sh "$0" play "$f" "$MODE" "$SECS" 2>&1 | grep -E "^(INFO|STATUS|STATS|RESULT|VERDICT|daemon|DAEMON)"
        break
    done
}

cpu_sample() {
    for t in /proc/$1/task/*; do
        tid=$(basename $t)
        name=$(cat $t/comm 2> /dev/null)
        ticks=$(awk '{print $14 + $15}' $t/stat 2> /dev/null)
        echo "$tid $name $ticks"
    done
}

sys_busy() {
    awk '/^cpu /{idle=$5+$6; total=0; for (i=2;i<=NF;i++) total+=$i; print idle, total}' /proc/stat
}

do_cpu() {
    FILE=${2:?usage: board_video.sh cpu <file> [soft|hw] [seconds]}
    MODE=${3:-soft}
    SECS=${4:-10}
    LOG=/tmp/video_cpu.out
    $CLI -p "$MODE" $CLIOPTS -t $((SECS * 1000 + 15000)) -c "play;sleep $((SECS * 1000));status;stop" "$FILE" > $LOG 2>&1 &
    PID=$!
    sleep 3
    cpu_sample $PID > /tmp/cpu1.txt
    set -- $(sys_busy)
    I1=$1
    T1=$2
    U1=$(cut -d' ' -f1 /proc/uptime)
    sleep 3
    cpu_sample $PID > /tmp/cpu2.txt
    set -- $(sys_busy)
    I2=$1
    T2=$2
    U2=$(cut -d' ' -f1 /proc/uptime)
    echo "== $MODE $FILE"
    echo "== per thread cpu over $(awk -v a=$U1 -v b=$U2 'BEGIN{printf "%.1f", b-a}')s, 100 percent is one core"
    awk -v u1=$U1 -v u2=$U2 'NR==FNR{t1[$1]=$3; n[$1]=$2; next} {d=($3-t1[$1]); printf "%5.1f%%  tid=%s %s\n", d/(100*(u2-u1))*100, $1, $2}' /tmp/cpu1.txt /tmp/cpu2.txt | sort -rn | head -12
    awk -v i1=$I1 -v i2=$I2 -v t1=$T1 -v t2=$T2 'BEGIN{printf "system busy: %.1f%% of both cores\n", 100*(1-(i2-i1)/(t2-t1))}'
    echo "== top, all processes while playing"
    top -bn1 | sed -n 1,16p | cut -c1-110
    echo "cores: $(grep -c '^processor' /proc/cpuinfo)  features: $(grep -m1 Features /proc/cpuinfo | grep -o 'neon\|vfpv4\|vfpv3' | tr '\n' ' ')"
    wait $PID
    grep -E "^(INFO|STATUS|STATS|RESULT|VERDICT|CHECK)" $LOG | cut -c1-200
    if ! grep -q "^RESULT" $LOG; then
        echo "NO RESULT: the player ended without finishing, last lines of its log:"
        tail -n 5 $LOG | cut -c1-200
        echo "kernel hints:"
        dmesg | tail -n 300 | grep -iE "out of memory|oom|killed process|SIG\[|aee: process|segfault" | tail -n 6
    fi
    echo "memory: $(free | sed -n 2p)"
}

do_ffinfo() {
    echo "neon configure flag: $(grep -a -c -e '--enable-neon' $LIB)"
    echo "asm disabled flag: $(grep -a -c -e '--disable-asm' $LIB)"
    echo "cpu flag: $(grep -a -o -e '--cpu=[a-z0-9-]*' $LIB | head -1)"
    echo "small flag: $(grep -a -c -e '--enable-small' $LIB)"
}

irq_snap() {
    awk '{ id=$1; sum=0; name=""; for (i = 2; i <= NF; i++) { if ($i ~ /^[0-9]+$/) sum += $i; else name = name " " $i } print id "|" sum "|" name }' /proc/interrupts
}

do_irq() {
    shift
    irq_snap > /tmp/irq1.txt
    do_play play "$@" > /tmp/irq_play.out 2>&1
    irq_snap > /tmp/irq2.txt
    grep -E "^(INFO|RESULT|VERDICT|HW|daemon|DAEMON)" /tmp/irq_play.out | cut -c1-170
    echo "== interrupt counters that grew during the run"
    awk -F'|' 'NR==FNR { a[$1] = $2; next } { d = $2 - a[$1]; if (d > 0) printf "%8d  irq %s %s\n", d, $1, $3 }' /tmp/irq1.txt /tmp/irq2.txt | sort -rn | head -14
}

do_snap() {
    echo "== cpu"
    top -bn1 | head -12
    echo "== fds of daemon"
    P=$(daemon_pid)
    [ -n "$P" ] && ls -l /proc/$P/fd 2>/dev/null | grep -E 'adec|stcdev|mp4|mkv|avi|sdcard' 
    echo "== fds of app"
    A=$(pidof hcn_application)
    [ -n "$A" ] && ls -l /proc/$A/fd 2>/dev/null | grep -E 'snd|mp4|mkv|avi|sdcard'
    echo "== dmesg"
    dmesg | grep -iE 'MM\]|aee:|vdec|VDEC|overlay|surface' | tail -25
    echo "== memory"
    free
}

do_matrix() {
    DIR=${2:?usage: board_video.sh matrix <dir> [auto|hw|soft] [seconds] [glob]}
    MODE=${3:-hw}
    SECS=${4:-4}
    OUTDIR=/data
    [ -w /data ] || OUTDIR=/tmp
    OUT=${OUT:-$OUTDIR/video_matrix_$MODE.tsv}
    PLAY_MS=$((SECS * 1000))
    MIN_POS=$((PLAY_MS * 60 / 100))
    printf 'file\tcodec\twidth\theight\tfps\tkbps\tbackend\tverdict\treason\tpos_ms\tframes\tdaemon\n' > "$OUT"
    GLOB=${5:-*}
    for f in "$DIR"/$GLOB; do
        [ -f "$f" ] || continue
        name=$(basename "$f")
        case "$name" in
            *.mp4|*.m4v|*.mov|*.3gp|*.avi|*.mkv|*.webm|*.flv|*.ts|*.mpg|*.mpeg|*.vob|*.wmv|*.asf|*.rm|*.rmvb) ;;
            *) continue ;;
        esac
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
        case "$reason" in video_*) played=0 ;; esac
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

}

case "$STEP" in
    check) do_check ;;
    volume) do_volume ;;
    play) do_play "$@" ;;
    switch) do_switch "$@" ;;
    snap) do_snap ;;
    irq) do_irq "$@" ;;
    batch) do_batch "$@" ;;
    cpu) do_cpu "$@" ;;
    ffinfo) do_ffinfo ;;
    real) do_real "$@" ;;
    dstate) dstate ;;
    vlog) vlog 80 ;;
    crash) crash 45 ;;
    matrix) do_matrix "$@" ;;
    *) echo "usage: board_video.sh [check|volume|play <file> [mode] [secs]|switch <file> [kill_after_secs] [total_secs]|snap|irq <file> [mode] [secs]|dstate|vlog|crash|batch <dir> [mode] [secs] [glob]|real <dir> <ext> [mode] [secs]|cpu <file> [mode] [secs]|ffinfo|matrix <dir> [mode] [secs] [glob]]"; exit 2 ;;
esac
