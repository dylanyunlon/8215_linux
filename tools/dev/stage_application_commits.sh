#!/bin/bash
set -e
SRC=${1:?usage: $0 <path to .../vendor/hcn/application in the 8215_linux clone> <integration.patch> [branch-name]}
PATCH=${2:?usage: $0 <application tree> <integration.patch> [branch-name]}
BRANCH=${3:-music_app}
[ -f "$SRC/lvgl/lvgl_app/screens/ui_Music.c" ] || { echo "not an application tree with the music screens: $SRC"; exit 1; }
[ -f "$PATCH" ] || { echo "patch not found: $PATCH"; exit 1; }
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
git apply --check "$PATCH" || { echo "the patch does not apply to this clone (someone changed those files after commit 0995271); nothing was changed"; exit 1; }

ORIG=$(git rev-parse --abbrev-ref HEAD)
DONE=0
cleanup() {
    if [ "$DONE" -ne 1 ]; then
        echo
        echo "failed; restoring $ORIG and removing the partial branch $BRANCH"
        git reset -q --hard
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
commit() {
    git commit -q -F - <<MSG
$1

[升级方式]OTA升级

[重点验证项]$2
MSG
}

put adapters/music/CMakeLists.txt adapters/music/src/music_backend.c
commit "[feat][application]: 增加本地音乐构建配置" "不影响现有构建"

put lvgl/lvgl_app/screens/ui_Music.c lvgl/lvgl_app/screens/ui_Music.h \
    lvgl/lvgl_app/screens/ui_Music_cf.c lvgl/lvgl_app/screens/ui_Music_cf.h lvgl/lvgl_app/screens/ui_Music_style.h \
    lvgl/lvgl_app/screens/music_art.c lvgl/lvgl_app/screens/music_art.h \
    lvgl/lvgl_app/screens/music_search.c lvgl/lvgl_app/screens/music_search.h \
    lvgl/lvgl_app/screens/music_pinyin.c lvgl/lvgl_app/screens/music_pinyin.h lvgl/lvgl_app/screens/music_pinyin_table.c \
    lvgl/lvgl_app/frameworks/music_focus.c lvgl/lvgl_app/frameworks/music_focus.h \
    lvgl/lvgl_app/frameworks/music_logic.c lvgl/lvgl_app/frameworks/music_logic.h \
    lvgl/lvgl_app/frameworks/music_post.c lvgl/lvgl_app/frameworks/music_post.h
commit "[feat][application]: 增加本地音乐界面" "不影响现有构建"

git apply --index "$PATCH"
commit "[feat][application]: 接入本地音乐模块" "默认关闭,开启后扫描/播放/收藏/封面/歌词"

DONE=1
echo
git log --oneline -4
