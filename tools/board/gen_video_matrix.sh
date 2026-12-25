#!/bin/sh
set -u
OUT=${1:-/tmp/video_matrix}
MODE=${2:-quick}
SECS=${SECS:-6}
mkdir -p "$OUT"
MANIFEST="$OUT/manifest.tsv"
: > "$MANIFEST"
F="ffmpeg -loglevel error -y"
made=0
skipped=0

enc_ok() {
    ffmpeg -hide_banner -encoders 2>/dev/null | grep -q " $1 "
}

gen() {
    codec=$1; enc=$2; ext=$3; w=$4; h=$5; fps=$6; kbps=$7; acodec=$8; shift 8
    name="${codec}_${w}x${h}_${fps}fps_${kbps}k.${ext}"
    if ! enc_ok "$enc"; then
        skipped=$((skipped+1))
        return 0
    fi
    if $F -f lavfi -i "testsrc2=size=${w}x${h}:rate=${fps}" -f lavfi -i "sine=frequency=440:sample_rate=48000" \
        -t "$SECS" -c:v "$enc" -b:v "${kbps}k" -maxrate "${kbps}k" -bufsize "$((kbps*2))k" -c:a "$acodec" -ac 2 "$@" "$OUT/$name" 2>/dev/null; then
        printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$name" "$codec" "$w" "$h" "$fps" "$kbps" "$acodec" >> "$MANIFEST"
        made=$((made+1))
    else
        rm -f "$OUT/$name"
        skipped=$((skipped+1))
    fi
}

rate_for() {
    echo $(( $1 * $2 * $3 / 10 / 1000 ))
}

sweep_codec() {
    codec=$1; enc=$2; ext=$3; acodec=$4; shift 4
    for res in 320x240 640x360 854x480 1280x720 1920x1080; do
        w=${res%x*}; h=${res#*x}
        k=$(rate_for "$w" "$h" 30)
        [ "$k" -lt 300 ] && k=300
        gen "$codec" "$enc" "$ext" "$w" "$h" 30 "$k" "$acodec" "$@"
    done
    for k in 500 1500 4000 8000 16000; do
        gen "$codec" "$enc" "$ext" 1280 720 30 "$k" "$acodec" "$@"
    done
    for fps in 24 50 60; do
        gen "$codec" "$enc" "$ext" 854 480 "$fps" 2500 "$acodec" "$@"
    done
}

quick_codec() {
    codec=$1; enc=$2; ext=$3; acodec=$4; shift 4
    gen "$codec" "$enc" "$ext" 640 360 30 1000 "$acodec" "$@"
    gen "$codec" "$enc" "$ext" 1280 720 30 3000 "$acodec" "$@"
    gen "$codec" "$enc" "$ext" 1920 1080 30 6000 "$acodec" "$@"
}

run_codec() {
    if [ "$MODE" = full ]; then sweep_codec "$@"; else quick_codec "$@"; fi
}

run_codec h264 libx264 mp4 aac -profile:v main -pix_fmt yuv420p
run_codec h264_high libx264 mkv ac3 -profile:v high -pix_fmt yuv420p
run_codec hevc libx265 mp4 aac -pix_fmt yuv420p -tag:v hvc1
run_codec mpeg4 mpeg4 avi mp3
run_codec msmpeg4v3 msmpeg4 avi mp3
run_codec mpeg2video mpeg2video mpg mp2
run_codec mpeg1video mpeg1video mpg mp2
run_codec mjpeg mjpeg avi mp3 -pix_fmt yuvj420p
run_codec vp8 libvpx webm libopus
run_codec wmv1 wmv1 asf wmav2
run_codec wmv2 wmv2 asf wmav2
for sz in 176x144 352x288 704x576; do
    gen h263 h263 3gp "${sz%x*}" "${sz#*x}" 30 800 aac
done

echo "made=$made skipped=$skipped dir=$OUT manifest=$MANIFEST"
