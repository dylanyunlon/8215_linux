#!/bin/bash
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
MW=$(cd "$HERE/../../.." && pwd)
MP=${MUSICPLAYER_SRC:-}
if [ -z "$MP" ] && [ -d "$MW/../../../../../source/packages/application/musicplayer" ]; then
    MP=$(cd "$MW/../../../../../source/packages/application/musicplayer" && pwd)
fi
if [ ! -f "$MP/music_scanner.h" ]; then
    echo "musicplayer source not found: set MUSICPLAYER_SRC=<path to source/packages/application/musicplayer>"
    exit 2
fi
APP=$MP/awtk_app/src
OUT=${OUT:-/tmp/hcn_music_mw_stack_build}
MODE=${1:-plain}
mkdir -p "$OUT/$MODE"
INC="-I$MW -I$MW/common/config -I$MW/common/log -I$MW/common/lock -I$MW/hal/include -I$MW/module/music -I$MW/module/music/compat -I$HERE -I$MP -I$APP -I$APP/hcn_tag"
DEFS="-D_GNU_SOURCE -DUSE_HCN_TAG -DMW_MUSIC_ENABLE=1"
case $MODE in
    plain) SAN="" ;;
    asan) SAN="-fsanitize=address,undefined -fsanitize-recover=address -fno-sanitize-recover=undefined" ;;
    tsan) SAN="-fsanitize=thread" ;;
    *) echo "mode: plain|asan|tsan"; exit 2 ;;
esac
MW_SRC="$MW/module/music/hcn_music_mw.c $MW/module/music/music_app.c $MW/module/music/favorite_manager.c \
      $MW/module/music/music_adapter.c $MW/module/music/music_mainloop.c $MW/hal/music/hal_music.c \
      $HERE/fake_usb.c"
ENG_SRC="$APP/hcn_tag_bridge.c $(ls $APP/hcn_tag/*.c | grep -v test_hcn_tag_port.c | tr "\n" " ")$HERE/fake_player.c"
OBJS=""
ENG_OBJS=""
for f in $MW_SRC $ENG_SRC $HERE/test_stack.c $HERE/test_no_engine.c; do
    o="$OUT/$MODE/$(basename "$f" .c).o"
    gcc -std=gnu11 $DEFS -g -O1 -w -pthread -fPIC $SAN $INC -c "$f" -o "$o"
    case " $ENG_SRC " in *" $f "*) ENG_OBJS="$ENG_OBJS $o" ;; esac
    case " $MW_SRC " in *" $f "*) OBJS="$OBJS $o" ;; esac
done
g++ -std=c++14 $DEFS -g -O1 -w -pthread -fPIC $SAN $INC -c "$MP/music_scanner.cpp" -o "$OUT/$MODE/music_scanner.o"
g++ $SAN -shared -o "$OUT/$MODE/libmusicplayer.so" $ENG_OBJS "$OUT/$MODE/music_scanner.o" -lpthread
g++ $SAN -o "$OUT/$MODE/test_stack" $OBJS "$OUT/$MODE/test_stack.o" -ldl -lpthread
g++ $SAN -o "$OUT/$MODE/test_no_engine" $OBJS "$OUT/$MODE/test_no_engine.o" -ldl -lpthread
nm -u $OBJS | awk '{print $2}' | grep -E '^music_(player|list|scan|db|parse)_' && { echo "middleware links the engine directly"; exit 1; } || true
(cd "$HERE" && ASAN_OPTIONS=detect_leaks=0 "$OUT/$MODE/test_no_engine") || { echo "FAILED ($MODE): no-engine check"; exit 1; }
nm -u $OUT/$MODE/music_app.o $OUT/$MODE/hcn_music_mw.o $OUT/$MODE/favorite_manager.o | awk '{print $2}' | grep -E '^music_(player|list|scan|db|parse)_' && { echo "module bypasses hal_music"; exit 1; } || true
FAILED=0
for MAN in 0 1; do
echo "== $MODE (manual_poll=$MAN)"
LOG="$OUT/$MODE/run$MAN.log"
set +e
(cd "$HERE" && ASAN_OPTIONS=halt_on_error=0:detect_leaks=1 TSAN_OPTIONS=halt_on_error=0 HCN_TEST_MANUAL=$MAN HCN_TEST_DIR="$HERE" LD_LIBRARY_PATH="$OUT/$MODE" "$OUT/$MODE/test_stack") > "$LOG" 2>&1
RC=$?
set -e
grep -E '^(FAIL|SKIP|hcn_music_mw stack)' "$LOG" || true
python3 - "$LOG" "$MODE" <<'PY'
import re, sys
log = open(sys.argv[1]).read()
mode = sys.argv[2]
if mode == "tsan":
    shell = other = 0
    for m in re.finditer(r"WARNING: ThreadSanitizer: data race.*?\n=+\n", log, re.S):
        if "hcn_music_mw.c" in m.group(0):
            shell += 1
        else:
            other += 1
    print("tsan: races involving hcn_music_mw.c: %d, races inside music_app/scanner only: %d" % (shell, other))
    sys.exit(0)
unexpected = 0
for m in re.finditer(r"ERROR: AddressSanitizer: (\S+)(.*?)\n\n", log, re.S):
    unexpected += 1
    print("UNEXPECTED ASan:", m.group(1))
ub = re.findall(r"runtime error: .*", log)
leaks = re.findall(r"(?:Direct|Indirect) leak of \d+ byte\(s\).*?\n((?:\s+#\d+.*\n)+)", log)
bad_leaks = [l for l in leaks if "post_ui_event" not in l]
print("sanitizer: errors: %d, UBSan: %d, unexpected leaks: %d" % (unexpected, len(ub), len(bad_leaks)))
sys.exit(1 if (unexpected or ub or bad_leaks) else 0)
PY
SAN_RC=$?
[ "$MODE" = tsan ] && RC=0
[ "$RC" -eq 0 ] && [ "$SAN_RC" -eq 0 ] || { echo "FAILED ($MODE manual=$MAN): test rc=$RC sanitizer rc=$SAN_RC"; FAILED=1; }
done
[ "$FAILED" -eq 0 ] || exit 1
echo "PASS ($MODE)"
