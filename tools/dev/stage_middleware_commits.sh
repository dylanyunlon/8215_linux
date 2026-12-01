#!/bin/bash
set -e
SRC=${1:?usage: $0 <path to .../vendor/hcn/middleware in the 8215_linux clone> [branch-name]}
BRANCH=${2:-music_mw}
[ -f "$SRC/module/music/hcn_music_mw.c" ] || { echo "not a middleware tree with the music module: $SRC"; exit 1; }
[ -d .git ] && [ -f Makefile ] && [ -d core ] || { echo "run this from the root of your middleware clone"; exit 1; }
[ -z "$(git status --porcelain)" ] || { echo "working tree is not clean; commit or stash first"; git status --short | head -5; exit 1; }

if [ -z "$(git config user.email)" ] || [ -z "$(git config user.name)" ]; then
    echo "git identity is not set in this repository. Use the name and email registered in your Gerrit account:"
    echo "  git config user.name  \"<your name>\""
    echo "  git config user.email \"<your Gerrit email>\""
    exit 1
fi
if [ ! -x .git/hooks/commit-msg ] && [ -z "$ALLOW_NO_HOOK" ]; then
    echo "missing .git/hooks/commit-msg: Gerrit needs a Change-Id in every commit message."
    echo "install the Gerrit commit-msg hook first (or set ALLOW_NO_HOOK=1 to skip this check)."
    exit 1
fi
if git rev-parse -q --verify "refs/heads/$BRANCH" >/dev/null; then
    echo "branch $BRANCH already exists; delete it first (git branch -D $BRANCH) or pass another name"
    exit 1
fi

UPSTREAM=$(git rev-parse -q --verify '@{u}' 2>/dev/null || true)
if [ -n "$UPSTREAM" ] && [ "$(git rev-parse HEAD)" != "$UPSTREAM" ] && [ -z "$ALLOW_DIVERGED" ]; then
    echo "HEAD is not the tip of its upstream branch ($(git rev-parse --abbrev-ref '@{u}')):"
    echo "  HEAD     $(git log -1 --format='%h %an: %s' HEAD)"
    echo "  upstream $(git log -1 --format='%h %an: %s' "$UPSTREAM")"
    echo "the chain must be built on the unmodified Gerrit tip. If you rewrote or amended a commit by mistake:"
    echo "  git reset --hard $(git rev-parse --abbrev-ref '@{u}')"
    exit 1
fi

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

put hal/include/hal_music.h hal/include/hal_music_types.h hal/music/hal_music.c hal/music/hal_music_engine.h
commit "[feat][mw][music]: 新增 hal_music 引擎接口层(28 个薄封装 + 引擎类型头)" "仅新增文件且未加入 Makefile,不影响现有构建"

put module/music/music_app.c module/music/music_app.h module/music/favorite_manager.c module/music/favorite_manager.h \
    module/music/usb_monitor.c module/music/usb_monitor.h module/music/darray.h \
    module/music/music_adapter.c module/music/music_adapter.h module/music/music_mainloop.c module/music/compat/awtk.h
commit "[feat][mw][music]: 新增本地音乐模块业务层(播放列表/收藏/U盘检测/事件适配)" "由 musicplayer 包原样搬入,引擎调用统一经 hal_music,未加入 Makefile"

put module/music/hcn_music_mw.c module/music/hcn_music_mw.h
commit "[feat][mw][music]: 新增本地音乐模块门面 hcn_music_mw(49 个接口)" "MW_MUSIC_ENABLE=0 时为空桩,调用点无需 #if 包裹"

put module/music/test/abi_engine.cpp module/music/test/abi_main.c module/music/test/abi_mw.c module/music/test/abi_table.h \
    module/music/test/fake_music_app.c module/music/test/fake_music_app.h module/music/test/fake_player.c \
    module/music/test/fake_usb.c module/music/test/fake_usb.h module/music/test/gen_fixtures.py \
    module/music/test/run_abi_check.sh module/music/test/run_stack_tests.sh module/music/test/run_tests.sh \
    module/music/test/test_core.c module/music/test/test_mainloop.c module/music/test/test_stack.c
commit "[feat][mw][music]: 新增本地音乐模块单元/集成/ABI 一致性测试" "单元 186 项、集成 256 项(含 ASan/UBSan)、ABI 与引擎真实头文件逐字段比对 46 项"

put Makefile common/config/dev_config.h core/mw_init.c core/mw_modules.c core/mw_modules.h readMe.md
for old_mw in module/music/music_mw.c module/music/music_mw.h; do
    [ -f "$old_mw" ] && git rm -q -f -- "$old_mw"
done
commit "[feat][mw][music]: 接入本地音乐模块(Makefile/mw_init/模块表/MW_MUSIC_ENABLE)" "lib_mw.a 含 79 个音乐符号;最终可执行文件需链接 libmusicplayer.so;板上 SD 卡扫描/播放/收藏/封面/歌词已验证"

DONE=1
echo
git log --oneline -6
echo
echo "tree equals source (should print nothing):"
diff -rq --exclude=.git --exclude=build . "$SRC" | head -5 || true
