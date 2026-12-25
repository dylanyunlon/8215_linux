#!/bin/sh
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
V=$(cd "$HERE/.." && pwd)
TOP=$(cd "$V/../../../.." && pwd)
SAMPLES=${SAMPLES:-/tmp/vsamples}
FFPREFIX=${FFPREFIX:?FFPREFIX is required}
fails=0
check() {
    if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got '$2' want '$3'"; fails=$((fails+1)); fi
}
make -s -C "$V" clean >/dev/null 2>&1
make -s -C "$V" HOST_CHECK=1 CC=g++ CC_C=gcc SYSROOT_DIR=/ TOPDIR="$TOP" FF_PREFIX="$FFPREFIX" all >/dev/null 2>&1 || { echo "FAIL build"; exit 1; }
CLI="$V/video_app_cli"
export LD_LIBRARY_PATH="$V"

out=$("$CLI" -i "$SAMPLES/h264_aac_640x360.mp4")
check "info exit" $? 0
echo "$out" | grep -q "video=h264 640x360 fps=25.00" ; check "info fields" $? 0
echo "$out" | grep -q "CHECK ok=1 backend=1 reason=none" ; check "check hw" $? 0

out=$("$CLI" -q -p soft -a none_such_device -c "play;wait-end 6000" "$SAMPLES/h264_aac_640x360.mp4")
check "soft exit" $? 0
echo "$out" | grep -q "RESULT .*backend=2 state=ended" ; check "soft ended" $? 0
n=$(echo "$out" | sed -n 's/.*frames=\([0-9]*\).*/\1/p' | tail -1)
[ "${n:-0}" -ge 20 ] ; check "soft frames" $? 0

out=$("$CLI" -q -p hw -c "play;sleep 200;pause;sleep 50;resume;seek 500;sleep 100;stop" "$SAMPLES/h264_aac_640x360.mp4")
check "hw exit" $? 0
echo "$out" | grep -q "RESULT .*backend=1 state=stopped" ; check "hw stopped" $? 0

out=$("$CLI" -q -p hw "$SAMPLES/h264_4k.mp4")
check "unsupported exit" $? 1
echo "$out" | grep -q "open=fail reason=video_resolution" ; check "unsupported reason" $? 0

out=$("$CLI" -q -p soft -c "play" "$SAMPLES/vp9.webm")
check "no decoder exit" $? 1
echo "$out" | grep -q "open=fail reason=video_codec" ; check "no decoder reason" $? 0

make -s -C "$V" clean >/dev/null 2>&1
rm -f "$V"/tests/*.o
[ $fails -eq 0 ] && echo "cli smoke passed" && exit 0
exit 1
