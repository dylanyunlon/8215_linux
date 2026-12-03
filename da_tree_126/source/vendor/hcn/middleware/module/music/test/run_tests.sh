#!/bin/bash
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
MW=$(cd "$HERE/../../.." && pwd)
OUT=${OUT:-/tmp/hcn_music_mw_test}
mkdir -p "$OUT"
INC="-I$MW -I$MW/common/config -I$MW/common/log -I$MW/common/lock -I$MW/hal/include -I$MW/module/music -I$MW/module/music/compat -I$HERE"
SRCS="$MW/module/music/hcn_music_mw.c $HERE/fake_music_app.c $MW/module/music/music_adapter.c $MW/module/music/music_mainloop.c $HERE/test_core.c"
CFLAGS="-std=gnu11 -D_GNU_SOURCE -DMW_MUSIC_ENABLE=1 -g -O1 -Wall -Wextra -Wno-unused-parameter -pthread"
run() {
    echo "== $1"
    gcc $CFLAGS $2 $INC $SRCS -o "$OUT/t_$1"
    "$OUT/t_$1"
}
run plain ""
run asan_ubsan "-fsanitize=address,undefined -fno-sanitize-recover=undefined"
run tsan "-fsanitize=thread"
run_image() {
    echo "== image $1"
    gcc $CFLAGS $2 $INC -I$MW/3rd/stb $MW/module/music/music_image.c $HERE/test_image.c -o "$OUT/ti_$1"
    "$OUT/ti_$1" $IMG_SAMPLES
}
IMG_DIR="$OUT/img"
mkdir -p "$IMG_DIR"
python3 "$HERE/gen_image_samples.py" "$IMG_DIR"
IMG_SAMPLES=$(ls "$IMG_DIR"/*.jpg "$IMG_DIR"/*.png "$IMG_DIR"/*.gif "$IMG_DIR"/*.bmp)
run_image plain ""
run_image asan_ubsan "-fsanitize=address,undefined -fno-sanitize-recover=undefined"
run_image tsan "-fsanitize=thread"
if [ -n "$MUSICPLAYER_SRC" ] || [ -d "$MW/../../../../../source/packages/application/musicplayer" ]; then
    echo "== abi"
    bash "$HERE/run_abi_check.sh"
else
    echo "== abi: skipped (set MUSICPLAYER_SRC to run it)"
fi
echo ALL_PASS
