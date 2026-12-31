#!/bin/bash
EXPECT=
REPO=${REPO:-$HOME/Downloads/8215_linux_lvgl}
BRANCH=${BRANCH:-mw_video_soft}
BASE_BRANCH=${BASE_BRANCH:-mw_video_module}
BUNDLE=${BUNDLE:-$(ls -t $HOME/Downloads/${BRANCH}_*.bundle 2> /dev/null | head -1)}
USE_BUNDLE=1
[ -n "$BUNDLE" ] || USE_BUNDLE=0
HOST=${HOST:-c126}
DA=${DA:-/work2/tanyunlong/dylan/AC8215_DA}
LOGDIR=${LOGDIR:-'$HOME/dylan'}
PKG=source/packages/application/videoplayer
BRC=source/vendor/autochips/proprietary/build/configs
SDKLIB=hcn_video_lvgl/adapters/media/sdk/video/lib
SSH="ssh -o ServerAliveInterval=30 $HOST"
STEP=${1:-all}

RUNTIME_FILES="Makefile libvideoplayer.map video_player.h video_internal.h video_backend.h video_audio.h video_ffcompat.h video_player.cpp video_hw.cpp video_probe.cpp video_soft.cpp video_alsa.cpp video_reason.c video_caps.c video_app_cli.c ffmpeg/build_ffmpeg.sh ffmpeg/video.options ffmpeg/0001-ffmpeg-pthreads.patch"
BR_FILES="package/application/videoplayer/Config.in package/application/videoplayer/videoplayer.mk"

fail() { echo "FAIL: $*"; exit 1; }

do_apply() {
    echo "== apply ($REPO)"
    cd "$REPO" || fail "no repo $REPO"
    [ -z "$(git status --porcelain --untracked-files=no)" ] || fail "tracked changes in the work tree, commit or stash first"
    if [ "$USE_BUNDLE" = 1 ] && [ -f "$BUNDLE" ]; then
        echo "bundle: $BUNDLE"
        git fetch -q origin "$BASE_BRANCH" 2> /dev/null || echo "could not fetch origin/$BASE_BRANCH, using local objects"
        git bundle verify "$BUNDLE" > /dev/null 2>&1 || fail "bundle does not verify, its base commit is missing; run: git fetch origin $BASE_BRANCH"
        git fetch -q "$BUNDLE" "$BRANCH" || fail "fetch from bundle"
    else
        echo "no bundle in $HOME/Downloads, fetching origin/$BRANCH"
        git fetch -q origin "$BRANCH" || fail "fetch origin $BRANCH"
    fi
    git checkout -q -B "$BRANCH" FETCH_HEAD || fail "checkout"
    if [ "$(git config --get core.sparseCheckout)" = true ]; then
        cur=$(git sparse-checkout list 2> /dev/null)
        if [ "$(git config --get core.sparseCheckoutCone)" = true ]; then
            git sparse-checkout set $cur "$PKG" "$BRC" hcn_video_lvgl tools/board || fail "sparse-checkout set"
        else
            git sparse-checkout set $cur "/$PKG/" "/$BRC/" /hcn_video_lvgl/ /tools/board/ || fail "sparse-checkout set"
        fi
        echo "sparse checkout: added video directories"
    fi
    got=$(git rev-parse --short=8 HEAD)
    git --no-pager log --oneline -3
    [ -z "$EXPECT" ] || [ "$got" = "$EXPECT" ] && echo "head $got" || fail "head is $got, expected $EXPECT; the newest bundle in Downloads is $(basename "$BUNDLE"), download ${BRANCH}_$EXPECT.bundle"
    for f in $RUNTIME_FILES; do [ -f "$PKG/$f" ] || fail "missing $PKG/$f"; done
    echo "files ok: $(echo $RUNTIME_FILES | wc -w)"
}

do_preflight() {
    echo "== preflight on $HOST"
    $SSH "bash -s" <<REMOTE
DA=$DA
ok=1
X=\$(ls \$DA/out/host/bin/*-g++ 2> /dev/null | head -1)
S=\$(ls -d \$DA/out/host/*/sysroot 2> /dev/null | head -1)
[ -n "\$X" ] && echo "ok    g++        \$X" || { echo "MISS  g++"; ok=0; }
[ -n "\$X" ] && [ -x "\${X%g++}gcc" ] && echo "ok    gcc" || { echo "MISS  gcc"; ok=0; }
[ -n "\$S" ] && echo "ok    sysroot    \$S" || { echo "MISS  sysroot"; ok=0; }
lib() {
    f=\$(find \$S/usr/lib \$S/lib -maxdepth 1 -name "\$1.so*" 2> /dev/null | head -1)
    [ -n "\$f" ] && echo "ok    \$1" || { echo "MISS  \$1"; ok=0; }
}
for l in libmsdkclient libasound libz libatomic; do lib \$l; done
chk() { [ -e "\$2" ] && echo "ok    \$1" || { echo "MISS  \$1  (\$2)"; ok=0; }; }
chk "atcsurface lib" "\$DA/prebuild/atcsurface/libsurface_atc.so"
chk "atcsurface hdr" "\$DA/prebuild/atcsurface/include/atcsurface.h"
chk "ffmpeg tarball" "\$DA/buildroot/dl/ffmpeg/ffmpeg-3.4.5.tar.xz"
chk "allmake" "\$DA/allmake.sh"
chk "videoplayer recipe reference (musicplayer.mk)" "\$DA/$BRC/package/application/musicplayer/musicplayer.mk"
command -v xz > /dev/null && echo "ok    xz" || { echo "MISS  xz"; ok=0; }
command -v patch > /dev/null && echo "ok    patch" || { echo "MISS  patch"; ok=0; }
echo "disk: \$(df -h \$DA | tail -1 | awk '{print \$4" free"}')"
[ \$ok = 1 ] && echo "preflight ok" || echo "preflight FAILED"
[ \$ok = 1 ]
REMOTE
}

do_sync() {
    echo "== sync to $HOST:$DA"
    cd "$REPO" || fail "no repo"
    dirs=$(for f in $RUNTIME_FILES; do dirname "$PKG/$f"; done | sort -u | tr "\n" " ")
    $SSH "cd $DA && for d in $dirs; do mkdir -p \$d; done; mkdir -p $BRC/package/application/videoplayer" || fail "mkdir"
    for f in $RUNTIME_FILES; do
        dst=$DA/$PKG/$f
        $SSH "[ -f $dst ] && cp $dst $dst.bak_before_video" 2> /dev/null
        scp -q "$PKG/$f" "$HOST:$dst" || fail "scp $f"
    done
    for f in $BR_FILES; do
        scp -q "$BRC/$f" "$HOST:$DA/$BRC/$f" || fail "scp $f"
    done
    bad=0
    for f in $RUNTIME_FILES; do
        a=$(md5sum < "$PKG/$f" | cut -c1-32)
        b=$($SSH "md5sum < $DA/$PKG/$f" | cut -c1-32)
        [ "$a" = "$b" ] || { echo "DIFF $f local=$a remote=$b"; bad=1; }
    done
    for f in $BR_FILES; do
        a=$(md5sum < "$BRC/$f" | cut -c1-32)
        b=$($SSH "md5sum < $DA/$BRC/$f" | cut -c1-32)
        [ "$a" = "$b" ] || { echo "DIFF $f local=$a remote=$b"; bad=1; }
    done
    [ $bad = 0 ] || fail "md5 mismatch"
    echo "md5 ok"
    $SSH "bash -s" <<REMOTE
cd $DA/$BRC || exit 1
L='source "\$BR2_EXTERNAL_AC8X_PATH/package/application/videoplayer/Config.in"'
if ! grep -q 'application/videoplayer/Config.in' Config.in; then
    if grep -q 'musicplayer_awtk/Config.in' Config.in; then
        sed -i '/package\/application\/musicplayer_awtk\/Config.in/a '"\$L" Config.in
    else
        echo "\$L" >> Config.in
    fi
    echo "Config.in: hook added"
else
    echo "Config.in: hook present"
fi
if ! grep -q '^BR2_PACKAGE_VIDEOPLAYER=y' configs/ac83xx_defconfig; then
    if grep -q '^BR2_PACKAGE_MUSICPLAYER_AWTK=y' configs/ac83xx_defconfig; then
        sed -i '/^BR2_PACKAGE_MUSICPLAYER_AWTK=y/a BR2_PACKAGE_VIDEOPLAYER=y' configs/ac83xx_defconfig
    else
        echo 'BR2_PACKAGE_VIDEOPLAYER=y' >> configs/ac83xx_defconfig
    fi
    echo "defconfig: entry added"
else
    echo "defconfig: entry present"
fi
h=\$(grep -ic videoplayer Config.in)
d=\$(grep -ic videoplayer configs/ac83xx_defconfig)
echo "Config.in videoplayer lines=\$h defconfig videoplayer lines=\$d"
[ "\$h" -ge 1 ] && [ "\$d" -ge 1 ] || { echo "hook or defconfig entry missing, add it by hand"; exit 1; }
REMOTE
}

do_build() {
    echo "== build on $HOST (private FFmpeg + engine, expect 15 to 30 min, log $LOGDIR/build_video.log)"
    $SSH "bash -s" <<REMOTE
D=$DA
cd \$D || exit 1
if ! grep -q '^BR2_PACKAGE_VIDEOPLAYER=y' out/.config 2>/dev/null || [ "$FULL" = 1 ]; then
    touch $BRC/configs/ac83xx_defconfig
    rm -f out/ac83xx_defconfig
    echo "defconfig regenerated"
fi
rm -rf out/build/ac83xx/videoplayer*
rm -rf \$D/$PKG/ffmpeg/prefix \$D/$PKG/ffmpeg/work
mkdir -p $LOGDIR
./allmake.sh -a nand-256-ddr-256 -d userdebug -m false > $LOGDIR/build_video.log 2>&1
echo "build-script-exit=\$?"
echo "build_errors=\$(grep -c 'Build error' $LOGDIR/build_video.log)"
grep -E "videoplayer.*(Error|error:)|undefined reference|build_ffmpeg" $LOGDIR/build_video.log | head -8
grep -E "^\[CHECK\]" $LOGDIR/build_video.log | tail -4
REMOTE
}

do_verify() {
    echo "== verify on $HOST"
    $SSH "bash -s" <<REMOTE
D=$DA
X=\$(ls \$D/out/host/bin/*-g++ | head -1)
X=\${X%g++}
L=\$D/out/target/ac83xx/usr/lib/libvideoplayer.so
C=\$D/out/target/ac83xx/usr/bin/video_app_cli
ST=\$D/$PKG/video_player.cpp
[ -f \$L ] || { echo "MISS libvideoplayer.so"; exit 1; }
echo "lib   \$(ls -l --time-style=full-iso \$L | awk '{print \$5, \$6, \$7}')  \$(md5sum < \$L | cut -c1-32)"
echo "src   \$(ls -l --time-style=full-iso \$ST | awk '{print \$6, \$7}')"
[ \$L -nt \$ST ] && echo "lib newer than source: yes" || echo "lib newer than source: NO"
echo "cli   \$([ -f \$C ] && ls -l \$C | awk '{print \$5}' || echo missing)"
echo "arch  \$(\${X}readelf -h \$L | grep -E 'Machine|Class' | tr -s ' ' | tr '\n' ';')"
echo "NEEDED:"
\${X}readelf -d \$L | grep NEEDED | sed 's/.*\[\(.*\)\]/  \1/'
n_msdk=\$(\${X}readelf -d \$L | grep -c 'libmsdkclient')
n_inproc=\$(\${X}readelf -d \$L | grep -c 'libatcmediaplayer')
n_ffm=\$(\${X}readelf -d \$L | grep -c 'libav\|libsw')
echo "NEEDED_libmsdkclient(want 1)=\$n_msdk"
echo "NEEDED_libatcmediaplayer(want 0)=\$n_inproc"
echo "NEEDED_libav_sw(want 0)=\$n_ffm"
exp=\$(\${X}nm -D --defined-only \$L | awk '{print \$3}' | grep -c '^video_')
leak=\$(\${X}nm -D --defined-only \$L | awk '{print \$3}' | grep -cE '^(av|sws|swr)_')
echo "exported_video_symbols(want 28)=\$exp"
echo "exported_ffmpeg_symbols(want 0)=\$leak"
sw=\$(strings -a \$L | grep -c 'h264')
echo "h264_strings(want>0)=\$sw"
REMOTE
}

do_diag() {
    echo "== diag on $HOST"
    $SSH "bash -s" <<REMOTE
L=$LOGDIR/build_video.log
W=$DA/out/build/ac83xx/videoplayer-1.0/ffmpeg/work
echo "-- log: \$L (\$(wc -l < \$L) lines)"
n=\$(grep -n 'build_ffmpeg.sh' \$L | head -1 | cut -d: -f1)
if [ -n "\$n" ]; then
    a=\$((n > 70 ? n - 70 : 1))
    echo "-- log lines \$a to \$((n + 3))"
    sed -n "\${a},\$((n + 3))p" \$L | cut -c1-220
else
    echo "-- no ffmpeg step in the log, last 60 lines"
    tail -60 \$L | cut -c1-220
fi
echo "-- first errors in the log"
grep -n -E 'error:|Error [0-9]|undefined reference|No such file|not found|cannot find' \$L | grep -v kernel | head -15 | cut -c1-220
if [ -f \$W/ffbuild/config.log ]; then
    echo "-- config.log tail"
    tail -45 \$W/ffbuild/config.log | cut -c1-220
else
    echo "-- no config.log under \$W"
    ls \$W 2> /dev/null | head -5
fi
REMOTE
}

do_pull() {
    echo "== pull artifacts to $REPO/$SDKLIB"
    cd "$REPO" || fail "no repo"
    mkdir -p "$SDKLIB"
    scp -q "$HOST:$DA/out/target/ac83xx/usr/lib/libvideoplayer.so" "$SDKLIB/libvideoplayer.so" || fail "scp lib"
    scp -q "$HOST:$DA/out/target/ac83xx/usr/bin/video_app_cli" "$SDKLIB/video_app_cli" 2> /dev/null || echo "no cli on target"
    md5sum "$SDKLIB"/*
    cmp -s hcn_video_lvgl/adapters/media/sdk/video/include/video_player.h $PKG/video_player.h && echo "sdk header matches engine header" || fail "sdk header differs"
}

do_push() {
    echo "== push $BRANCH to github"
    cd "$REPO" || fail "no repo"
    git --no-pager log --oneline "origin/$BASE_BRANCH..HEAD" 2> /dev/null | wc -l
    env -u GIT_ASKPASS -u SSH_ASKPASS -u VSCODE_GIT_ASKPASS_NODE -u VSCODE_GIT_ASKPASS_MAIN -u VSCODE_GIT_ASKPASS_EXTRA_ARGS -u VSCODE_GIT_IPC_HANDLE \
        git -c credential.helper= -c http.version=HTTP/1.1 push origin "HEAD:$BRANCH"
}

case "$STEP" in
    apply) do_apply ;;
    preflight) do_preflight ;;
    sync) do_sync ;;
    build) do_build ;;
    verify) do_verify ;;
    pull) do_pull ;;
    diag) do_diag ;;
    push) do_push ;;
    full) do_apply && do_push && do_preflight && do_sync && { do_build; do_verify || { do_diag; exit 1; }; } && do_pull ;;
    all) do_apply && do_preflight && do_sync && { do_build; do_verify || do_diag; } ;;
    *) echo "usage: $0 [apply|preflight|sync|build|verify|diag|pull|push|all|full]"; exit 2 ;;
esac
