#!/bin/bash
set -e
cd "$(dirname "$0")"
HERE=$PWD
APP=$(cd ../.. && pwd)
TOP=$(cd ../../.. && pwd)
LV=${LVGL_DIR:-/tmp/lvh}
[ -d "$LV/lvgl/src" ] || { mkdir -p "$LV"; git clone -q --depth 1 --branch v9.3.0 https://github.com/lvgl/lvgl.git "$LV/lvgl"; }
B=build${SAN:+_san}
SANF=${SAN:+-fsanitize=address,undefined -fno-omit-frame-pointer}
FONTS=$TOP/hcn_music_lvgl/lvgl/lvgl_app/fonts
INC="-I$B/conf -I. -I$LV -I$LV/lvgl -I$APP/adapters/media/include -I$APP/lvgl/lvgl_app/screens"
DEF="-DLV_CONF_INCLUDE_SIMPLE -D_GNU_SOURCE"
CF="$SANF -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter $INC $DEF"
mkdir -p "$B/lv" "$B/conf"
cp lv_conf.h "$B/conf/lv_conf.h"
if [ ! -f "$B/liblvgl_hl.a" ]; then
    export B SANF INC DEF
    find "$LV/lvgl/src" -name '*.c' -not -path '*/src/drivers/*' | xargs -P"$(nproc)" -I{} sh -c 'gcc -O1 -w $SANF -c $INC $DEF {} -o $B/lv/$(echo {} | md5sum | cut -c1-12).o'
    ar rcs "$B/liblvgl_hl.a" "$B"/lv/*.o
fi
for s in 20 32; do [ -f "$B/f$s.o" ] || gcc -O1 -w $INC $DEF -c "$FONTS/music_font_$s.c" -o "$B/f$s.o"; done
gcc $CF -c "$APP/lvgl/lvgl_app/screens/ui_Video.c" -o "$B/ui_Video.o"
gcc $CF -c fake_video_app.c -o "$B/fake.o"
gcc $CF -c shots.c -o "$B/shots.o"
gcc $SANF -o "$B/shots" "$B/shots.o" "$B/ui_Video.o" "$B/fake.o" "$B/f20.o" "$B/f32.o" "$B/liblvgl_hl.a" -lm -lpthread
rm -rf shots
"$B/shots"
