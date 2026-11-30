#!/bin/bash
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
MP=$(cd "$HERE/../.." && pwd)
ADAPTER=${ADAPTER_DIR:-$(cd "$MP/../../../../da_tree_126/source/vendor/hcn/application/adapters/music" && pwd)}
APP=$MP/awtk_app/src
OUT=${OUT:-/tmp/hcn_music_test}
mkdir -p "$OUT"
INC="-I$ADAPTER/include/compat -I$ADAPTER/include -I$HERE/../include -I$HERE -I$MP -I$APP -I$APP/hcn_tag"
SRCS="$HERE/../hcn_music_core.c $HERE/fake_music_app.c $ADAPTER/src/music_adapter.c $ADAPTER/src/music_mainloop.c $HERE/test_core.c"
CFLAGS="-std=gnu99 -D_GNU_SOURCE -g -O1 -Wall -Wextra -Wno-unused-parameter -pthread"
run() {
    echo "== $1"
    gcc $CFLAGS $2 $INC $SRCS -o "$OUT/t_$1"
    "$OUT/t_$1"
}
run plain ""
run asan_ubsan "-fsanitize=address,undefined -fno-sanitize-recover=undefined"
run tsan "-fsanitize=thread"
echo ALL_PASS
