#!/bin/bash
set -e
SRC=${1:?usage: $0 <path to .../vendor/hcn/middleware in the 8215_linux clone> <image.patch> [branch-name]}
PATCH=${2:?usage: $0 <middleware tree> <image.patch> [branch-name]}
BRANCH=${3:-music_image}
[ -f "$SRC/module/music/music_image.c" ] && [ -f "$SRC/module/music/stb_image.h" ] || { echo "not a middleware tree with the image decoding files: $SRC"; exit 1; }
[ -f "$PATCH" ] || { echo "patch not found: $PATCH"; exit 1; }
[ -d .git ] && [ -f Makefile ] && [ -d core ] && [ -d 3rd/cJson ] || { echo "run this from the root of your middleware clone"; exit 1; }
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
for f in module/music/stb_image.h module/music/music_image.c; do
    [ ! -e "$f" ] || { echo "$f already exists in this clone; refusing to overwrite it"; exit 1; }
done
git apply --check "$PATCH" || { echo "the patch does not apply to this clone (Makefile or hcn_music_mw.h differ from the version it was made against); nothing was changed"; exit 1; }

ORIG=$(git rev-parse --abbrev-ref HEAD)
DONE=0
cleanup() {
    if [ "$DONE" -ne 1 ]; then
        echo
        echo "failed; restoring $ORIG and removing the partial branch $BRANCH"
        git reset -q --hard
        git clean -fdq -- module/music/stb_image.h module/music/music_image.c 2>/dev/null || true
        git checkout -q "$ORIG"
        git branch -q -D "$BRANCH" 2>/dev/null || true
    fi
}
trap cleanup EXIT

git checkout -q -b "$BRANCH"
cp -p "$SRC/module/music/stb_image.h" module/music/stb_image.h
cp -p "$SRC/module/music/music_image.c" module/music/music_image.c
git add module/music/stb_image.h module/music/music_image.c
git apply --index "$PATCH"
git commit -q -F - <<MSG
[feat][mw][music]: 增加封面图片解码接口

[升级方式]OTA升级

[重点验证项]封面显示
MSG

DONE=1
echo
git log --oneline -3
echo
git --no-pager show --stat --format= HEAD
