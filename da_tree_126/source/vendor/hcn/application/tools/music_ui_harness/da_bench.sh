#!/bin/bash
set -e
HERE=$(cd "$(dirname "$0")" && pwd); REPO=$(cd "$HERE/../../.." && pwd)
D=$REPO/da_tree_126/source/vendor/hcn/application
W=${WORK:-/tmp/hcn_harness_app}
rm -rf "$W"; mkdir -p "$W/lvgl/lvgl_app" "$W/tools"
ln -s "$D/lvgl/lvgl_app/screens"    "$W/lvgl/lvgl_app/screens"
ln -s "$D/lvgl/lvgl_app/frameworks" "$W/lvgl/lvgl_app/frameworks"
ln -s "${FONTS:-$REPO/hcn_music_lvgl/lvgl/lvgl_app/fonts}" "$W/lvgl/lvgl_app/fonts"
ln -s "$D/adapters" "$W/adapters"
cp -r "$HERE" "$W/tools/music_ui_harness"; cp "$HERE/../check_font_coverage.py" "$W/tools/"
export MUSIC_SRC=$REPO/source/packages/application/musicplayer LVGL_DIR=${LVGL_DIR:-/tmp/lvh}
cd "$W/tools/music_ui_harness" && ./build.sh | tail -1 && ./bench.sh
