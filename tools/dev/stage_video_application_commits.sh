#!/bin/bash
set -e
SRC=${1:?usage: $0 <path to hcn_video_lvgl in the 8215_linux clone> <integration.patch> [branch-name]}
PATCH=${2:?usage: $0 <path to hcn_video_lvgl in the 8215_linux clone> <integration.patch> [branch-name]}
BRANCH=${3:-video_app}
[ -f "$SRC/lvgl/lvgl_app/screens/ui_Video.c" ] || { echo "not a video development tree: $SRC"; exit 1; }
[ -f "$PATCH" ] || { echo "patch not found: $PATCH"; exit 1; }
[ -f "$SRC/adapters/media/sdk/video/lib/libvideoplayer.so" ] || { echo "libvideoplayer.so is missing under $SRC/adapters/media/sdk/video/lib; run deploy_video.sh pull first"; exit 1; }
[ -d .git ] && [ -f hcn_app_config.cmake ] && [ -d lvgl ] || { echo "run this from the root of your application clone"; exit 1; }
[ -z "$(git status --porcelain)" ] || { echo "working tree is not clean; commit or stash first"; git status --short | head -5; exit 1; }

if [ -z "$(git config user.email)" ] || [ -z "$(git config user.name)" ]; then
    echo "git identity is not set in this repository. Use the name and email registered in your Gerrit account:"
    echo "  git config user.name  \"<your name>\""
    echo "  git config user.email \"<your Gerrit email>\""
    exit 1
fi
if [ ! -x .git/hooks/commit-msg ] && [ -z "$ALLOW_NO_HOOK" ]; then
    echo "missing .git/hooks/commit-msg: Gerrit needs a Change-Id in every commit message."
    exit 1
fi
UPSTREAM=$(git rev-parse -q --verify '@{u}' 2>/dev/null || true)
if [ -n "$UPSTREAM" ] && [ "$(git rev-parse HEAD)" != "$UPSTREAM" ] && [ -z "$ALLOW_DIVERGED" ]; then
    echo "HEAD is not the tip of its upstream branch ($(git rev-parse --abbrev-ref '@{u}')):"
    echo "  git reset --hard $(git rev-parse --abbrev-ref '@{u}')"
    exit 1
fi
if git rev-parse -q --verify "refs/heads/$BRANCH" >/dev/null; then
    echo "branch $BRANCH already exists; delete it first (git branch -D $BRANCH) or pass another name"
    exit 1
fi
for f in $(grep '^diff --git' "$PATCH" | sed -E 's#^diff --git a/(.*) b/.*#\1#'); do
    [ -f "$f" ] || { echo "the patch touches $f, which does not exist in this clone"; exit 1; }
done
git apply --check "$PATCH" || { echo "the patch does not apply to this clone; nothing was changed"; exit 1; }

ORIG=$(git rev-parse --abbrev-ref HEAD)
DONE=0
cleanup() {
    if [ "$DONE" -ne 1 ]; then
        echo
        echo "failed; restoring $ORIG and removing the partial branch $BRANCH"
        git reset -q --hard
        git clean -q -fd adapters/media lvgl/lvgl_app/screens lvgl/lvgl_app/fonts 2>/dev/null || true
        git checkout -q "$ORIG"
        git branch -q -D "$BRANCH" 2>/dev/null || true
    fi
}
trap cleanup EXIT

git checkout -q -b "$BRANCH"

put() {
    for f in "$@"; do
        [ ! -e "$f" ] || { echo "$f already exists in this clone; refusing to overwrite someone's file"; exit 1; }
        mkdir -p "$(dirname "$f")"
        cp -p "$SRC/$f" "$f"
        git add "$f"
    done
}
putdir() {
    for d in "$@"; do
        for f in $(cd "$SRC" && find "$d" -type f ! -path '*/tests/*' | sort); do
            put "$f"
        done
    done
}
commit() {
    git commit -q -F - <<MSG
$1

[升级方式]OTA升级

[重点验证项]$2
MSG
}

put adapters/media/include/media_video.h adapters/media/sdk/video/include/video_player.h \
    adapters/media/sdk/video/lib/libvideoplayer.so
putdir adapters/media/video
commit "[feat][application]: 增加本地视频适配层" "不影响现有构建"

put lvgl/lvgl_app/screens/ui_Video.c lvgl/lvgl_app/screens/ui_Video.h lvgl/lvgl_app/screens/ui_Video_style.h \
    lvgl/lvgl_app/screens/video_app.c lvgl/lvgl_app/screens/video_app.h \
    lvgl/lvgl_app/fonts/video_font_20.c lvgl/lvgl_app/fonts/video_font_32.c
commit "[feat][application]: 增加本地视频界面" "不影响现有构建"

git apply --index "$PATCH"
commit "[feat][application]: 接入本地视频模块" "默认关闭,hcn_app_config.cmake 里 HCN_APP_CFG_VIDEO 设为 ON 后编入,硬解软解自动选择,行车限制,拔卡处理"

DONE=1
echo
git log --oneline -4
