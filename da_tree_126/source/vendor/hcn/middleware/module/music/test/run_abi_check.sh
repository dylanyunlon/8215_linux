#!/bin/bash
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
MW=$(cd "$HERE/../../.." && pwd)
MP=${MUSICPLAYER_SRC:-$(cd "$MW/../../../../../source/packages/application/musicplayer" && pwd)}
OUT=${OUT:-/tmp/hcn_music_mw_abi}
mkdir -p "$OUT"
gcc -std=gnu11 -c -I"$MW/hal/include" -I"$HERE" "$HERE/abi_mw.c" -o "$OUT/abi_mw.o"
g++ -std=c++14 -c -I"$MP" -I"$HERE" -x c++ "$HERE/abi_engine.cpp" -o "$OUT/abi_engine.o"
gcc -std=gnu11 -c -I"$HERE" "$HERE/abi_main.c" -o "$OUT/abi_main.o"
g++ "$OUT/abi_main.o" "$OUT/abi_mw.o" "$OUT/abi_engine.o" -o "$OUT/abi_check"
"$OUT/abi_check"
