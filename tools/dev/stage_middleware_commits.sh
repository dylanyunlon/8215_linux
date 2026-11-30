#!/bin/bash
set -e
SRC=${1:?usage: $0 <path to .../vendor/hcn/middleware in the 8215_linux clone> [branch-name]}
BRANCH=${2:-music_mw}
[ -f "$SRC/module/music/hcn_music_mw.c" ] || { echo "not a middleware tree with the music module: $SRC"; exit 1; }
[ -d .git ] && [ -f Makefile ] && [ -d core ] || { echo "run this from the root of your middleware clone"; exit 1; }
[ -z "$(git status --porcelain)" ] || { echo "working tree is not clean; commit or stash first"; git status --short | head -5; exit 1; }

if [ ! -x .git/hooks/commit-msg ] && [ -z "$ALLOW_NO_HOOK" ]; then
    echo "missing .git/hooks/commit-msg: Gerrit needs a Change-Id in every commit message."
    echo "install the Gerrit commit-msg hook first (or set ALLOW_NO_HOOK=1 to skip this check)."
    exit 1
fi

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
commit "[feat][middleware]: 新增 hal_music 引擎接口层(28 个薄封装 + 引擎类型头)" "仅新增文件且未加入 Makefile,不影响现有构建"

put module/music/music_app.c module/music/music_app.h module/music/favorite_manager.c module/music/favorite_manager.h \
    module/music/usb_monitor.c module/music/usb_monitor.h module/music/darray.h \
    module/music/music_adapter.c module/music/music_adapter.h module/music/music_mainloop.c module/music/compat/awtk.h
commit "[feat][middleware]: 新增本地音乐模块业务层(播放列表/收藏/U盘检测/事件适配)" "由 musicplayer 包原样搬入,引擎调用统一经 hal_music,未加入 Makefile"

put module/music/hcn_music_mw.c module/music/hcn_music_mw.h
commit "[feat][middleware]: 新增本地音乐模块门面 hcn_music_mw(49 个接口)" "MW_MUSIC_ENABLE=0 时为空桩,调用点无需 #if 包裹"

put module/music/test/abi_engine.cpp module/music/test/abi_main.c module/music/test/abi_mw.c module/music/test/abi_table.h \
    module/music/test/fake_music_app.c module/music/test/fake_music_app.h module/music/test/fake_player.c \
    module/music/test/fake_usb.c module/music/test/fake_usb.h module/music/test/gen_fixtures.py \
    module/music/test/run_abi_check.sh module/music/test/run_stack_tests.sh module/music/test/run_tests.sh \
    module/music/test/test_core.c module/music/test/test_mainloop.c module/music/test/test_stack.c
commit "[test][middleware]: 本地音乐模块单元/集成/ABI 一致性测试" "单元 186 项、集成 256 项(含 ASan/UBSan)、ABI 与引擎真实头文件逐字段比对 46 项"

put Makefile common/config/dev_config.h core/mw_init.c core/mw_modules.c core/mw_modules.h
for old_mw in module/music/music_mw.c module/music/music_mw.h; do
    [ -f "$old_mw" ] && git rm -q -f -- "$old_mw"
done
commit "[feat][middleware]: 接入本地音乐模块(Makefile/mw_init/模块表/MW_MUSIC_ENABLE)" "lib_mw.a 含 79 个音乐符号;最终可执行文件需链接 libmusicplayer.so;板上 SD 卡扫描/播放/收藏/封面/歌词已验证"

echo
git log --oneline -6
echo
echo "tree equals source (should print nothing):"
diff -rq --exclude=.git --exclude=build . "$SRC" | head -5 || true
