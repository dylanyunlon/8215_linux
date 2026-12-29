#!/bin/sh
set -e
D=${1:-/tmp/vsamples}
mkdir -p "$D"
cd "$D"
F="ffmpeg -loglevel error -y"
$F -f lavfi -i testsrc=size=640x360:rate=25 -f lavfi -i sine=frequency=440:sample_rate=44100 -t 1 -c:v libx264 -b:v 400k -c:a aac -ac 2 h264_aac_640x360.mp4
$F -f lavfi -i testsrc=size=640x360:rate=25 -f lavfi -i sine=frequency=440:sample_rate=44100 -t 3 -c:v libx264 -g 25 -b:v 300k -c:a aac -ac 2 long_h264_aac.mp4
$F -f lavfi -i testsrc=size=320x240:rate=25 -t 2 -c:v libx264 -g 25 noaudio.mp4
$F -f lavfi -i testsrc=size=1920x1080:rate=30 -t 0.2 -c:v libx264 -preset ultrafast h264_1080p.mp4
$F -f lavfi -i testsrc=size=4096x2160:rate=30 -t 0.1 -c:v libx264 -preset ultrafast h264_4k.mp4
$F -f lavfi -i testsrc=size=320x240:rate=120 -t 0.2 -c:v libx264 -preset ultrafast h264_120fps.mp4
$F -f lavfi -i testsrc=size=320x240:rate=25 -f lavfi -i sine=frequency=330:sample_rate=22050 -t 1 -c:v mpeg4 -c:a mp3 mpeg4_mp3.avi
$F -f lavfi -i testsrc=size=320x240:rate=25 -t 0.5 -c:v libvpx-vp9 -b:v 200k vp9.webm
$F -f lavfi -i sine=frequency=440:sample_rate=44100 -t 1 -c:a libmp3lame audio_only.mp3
$F -f lavfi -i testsrc=size=640x360:rate=25 -f lavfi -i sine=frequency=330:sample_rate=44100 -t 2 -c:v mpeg2video -b:v 1500k -c:a mp2 -ac 2 mpeg2_ps.mpg
$F -f lavfi -i testsrc=size=320x240:rate=25 -f lavfi -i sine=frequency=330:sample_rate=48000 -t 1 -c:v libx264 -c:a ac3 h264_ac3.mkv
echo "$D"
