#!/bin/bash
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
MP=$(cd "$HERE/../.." && pwd)
ADAPTER=${ADAPTER_DIR:-$(cd "$MP/../../../../da_tree_126/source/vendor/hcn/application/adapters/music" && pwd)}
APP=$MP/awtk_app/src
OUT=${OUT:-/tmp/hcn_music_stack_build}
MODE=${1:-plain}
mkdir -p "$OUT/$MODE"
INC="-I$ADAPTER/include/compat -I$ADAPTER/include -I$HERE/../include -I$HERE -I$MP -I$APP -I$APP/hcn_tag"
DEFS="-D_GNU_SOURCE -DUSE_HCN_TAG"
grep -q music_list_append "$MP/music_scanner.h" && DEFS="$DEFS -DHCN_HAVE_MUSIC_LIST_APPEND"
case $MODE in
    plain) SAN="" ;;
    asan) SAN="-fsanitize=address,undefined -fsanitize-recover=address -fno-sanitize-recover=undefined" ;;
    tsan) SAN="-fsanitize=thread" ;;
    *) echo "mode: plain|asan|tsan"; exit 2 ;;
esac
CSRC="$HERE/../hcn_music_core.c $ADAPTER/src/music_adapter.c $ADAPTER/src/music_mainloop.c \
      $APP/music_app.c $APP/favorite_manager.c $APP/hcn_tag_bridge.c \
      $(ls $APP/hcn_tag/*.c | grep -v test_hcn_tag_port.c) \
      $HERE/fake_player.c $HERE/fake_usb.c $HERE/test_stack.c"
OBJS=""
for f in $CSRC; do
    o="$OUT/$MODE/$(basename "$f" .c).o"
    gcc -std=gnu99 $DEFS -g -O1 -w -pthread $SAN $INC -c "$f" -o "$o"
    OBJS="$OBJS $o"
done
g++ -std=c++14 $DEFS -g -O1 -w -pthread $SAN $INC -c "$MP/music_scanner.cpp" -o "$OUT/$MODE/music_scanner.o"
g++ $SAN -o "$OUT/$MODE/test_stack" $OBJS "$OUT/$MODE/music_scanner.o" -lpthread
FAILED=0
for MAN in 0 1; do
echo "== $MODE (manual_poll=$MAN)"
LOG="$OUT/$MODE/run$MAN.log"
set +e
(cd "$HERE" && ASAN_OPTIONS=halt_on_error=0:detect_leaks=1 HCN_TEST_MANUAL=$MAN HCN_TEST_DIR="$HERE" "$OUT/$MODE/test_stack") > "$LOG" 2>&1
RC=$?
set -e
grep -E '^(FAIL|SKIP|hcn_music stack)' "$LOG" || true
python3 - "$LOG" "$MODE" <<'PY'
import re, sys
log = open(sys.argv[1]).read()
mode = sys.argv[2]
known_uaf = unexpected = 0
for m in re.finditer(r"ERROR: AddressSanitizer: (\S+)(.*?)\n\n", log, re.S):
    if m.group(1) == "heap-use-after-free" and "build_folder_cache" in m.group(2):
        known_uaf += 1
    else:
        unexpected += 1
        print("UNEXPECTED ASan:", m.group(1))
if mode == "tsan":
    shell = other = 0
    for m in re.finditer(r"WARNING: ThreadSanitizer: data race.*?\n=+\n", log, re.S):
        if "hcn_music_core.c" in m.group(0):
            shell += 1
            if shell <= 3:
                print("TSAN race involving the shell:")
                for ln in m.group(0).splitlines()[:14]:
                    print("   " + ln[:150])
        else:
            other += 1
    print("tsan: races involving hcn_music_core.c: %d, races inside music_app/scanner only: %d" % (shell, other))
    sys.exit(1 if shell else 0)
ub = re.findall(r"runtime error: .*", log)
leaks = re.findall(r"(?:Direct|Indirect) leak of \d+ byte\(s\).*?\n((?:\s+#\d+.*\n)+)", log)
unexpected_leaks = [l for l in leaks if "post_ui_event" not in l]
print("sanitizer: known use-after-free in build_folder_cache: %d, unexpected errors: %d, UBSan: %d, unexpected leaks: %d"
      % (known_uaf, unexpected, len(ub), len(unexpected_leaks)))
sys.exit(1 if (unexpected or ub or unexpected_leaks) else 0)
PY
SAN_RC=$?
[ "$RC" -eq 0 ] && [ "$SAN_RC" -eq 0 ] || { echo "FAILED ($MODE manual=$MAN): test rc=$RC sanitizer rc=$SAN_RC"; FAILED=1; }
done
[ "$FAILED" -eq 0 ] || exit 1
echo "PASS ($MODE)"
