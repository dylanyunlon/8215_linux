# HCN 中间件 (lib_mw)

纯 C 核心静态库 `lib_mw.a`，供 UI（hcn_application，lvgl 仪表）进程链入使用；亦可编译成独立进程做调试（不依赖 UI）。

> 链入方式注意：应用侧 CMake 用 `-l:lib_mw.a`（GNU ld 精确文件名语法）链接，
> 不能写 `mw`（会展开成 `-lmw` 找 `libmw.so/libmw.a`，报 `cannot find -lmw`，
> 因为本库产物名带下划线）。详见 `application/编译使用.md` §6。

> 工具链：SDK 自带 buildroot 内部工具链 `arm-buildroot-linux-musleabihf-`
> （对应 defconfig：`BR2_ARM_EABIHF=y` + `BR2_TOOLCHAIN_BUILDROOT_MUSL=y`），
> 位于 `out/host/usr/bin/`。独立编译前需先在根目录 `make` 出 out/host 工具链。

## 1. 编译成静态库（链入工程）

走 buildroot 包 `lib_mw`（包定义见
`source/vendor/autochips/proprietary/build/configs/package/lib_mw/lib_mw.mk`）。

在**根目录**下执行。2026-09-20 起统一走 allmake.sh 透传模式（进程内自动
source ./setup，环境与全量构建一致；main.mk 有环境护栏，空环境裸 make 会被
`$(error)` 拦截）：

```
./allmake.sh -a nor-64-ddr-256 -d userdebug -m false lib_mw-rebuild
```

若需分两步先清后建，同样走透传（target 原样传给 make）：

```
./allmake.sh -a nor-64-ddr-256 -d userdebug -m false lib_mw-dirclean    # 彻底清理 lib_mw 构建目录
./allmake.sh -a nor-64-ddr-256 -d userdebug -m false lib_mw-rebuild     # 重新编译
```

> ⚠一次性前提：`out/` 必须先做过 defconfig（生成 `.br2-external.mk` 并在
> `.config` 选中 `BR2_PACKAGE_LIB_MW=y`）。新拉代码或 `out/.config` 旧时，
> 先跑一次（之后日常 rebuild 不用再跑）：
> ```
> ./allmake.sh -a nor-64-ddr-256 -d userdebug -m false defconfig
> ```
> 或直接跑一次全量 `./allmake.sh -a nor-64-ddr-256 -d userdebug -m false`。
> 跑完即可正常 `lib_mw-rebuild`；此时即使直接
> `make -C buildroot O=$(pwd)/out lib_mw-rebuild` 也不再需要
> `BR2_EXTERNAL=`（外部树已登记进 `out/`；此直连形式不经过 main.mk 护栏）。

编译成功后会生成 `lib_mw.a` 并安装到 `out/staging/usr/lib/`，
公共头安装到 `out/staging/usr/include/mw/`。
编译信息中可见：

```
✅[hcn_mw] hcn middleware build success  ->  lib_mw.a
```

## 2. 编译成独立调试进程

在**中间件目录**下执行（不打包进工程，仅用于本地调试）：

```
cd source/vendor/hcn/middleware
make clean          # 清除旧产物（切换 MW_BUILD 前必须先 clean，避免 build/*.o 混链）
make MW_BUILD=exe   # 编出独立进程 mw_app
```

编译成功后当前目录生成可执行程序 `mw_app`，编译信息中可见：

```
✅[hcn_mw] hcn middleware build success  ->  mw_app
```

`make MW_BUILD=exe` 默认使用 `out/host` 下的 SDK 工具链；若工具链不在默认路径，
可显式覆盖：`make MW_BUILD=exe CC=/path/to/arm-buildroot-linux-musleabihf-gcc AR=...ar`。

本地音乐模块（`MW_MUSIC_ENABLE`，默认 1）经 `hal_music` 调用播放引擎 `libmusicplayer.so`。
`hal_music` 在第一次使用时用 `dlopen` 加载该库，`lib_mw.a` 不引用引擎的任何符号，链接 `lib_mw.a` 的程序无需 `-lmusicplayer`；
板上没有该库或缺少接口时，`hcn_music_mw_open` 返回 `HCN_MUSIC_MW_ENOTSUP`，其余模块照常工作。
`hal/music/` 下的 `libmusicplayer.so`、`libhcn_music_db.so`、`libffmpeg.so` 是 `musicplayer` 包的板端预编译件。
`libffmpeg.so` 是 FFmpeg 3.4.5 的 `libavformat`、`libavcodec`、`libswresample`、`libavutil` 四个静态库合成的一个共享库，
只导出 `av*`、`swr*` 接口；原版 DA 的 defconfig 没有打开 FFmpeg，所以随带它。
这些库仅适用于 musl、硬浮点的 ARM 镜像（工具链 `arm-buildroot-linux-musleabihf`），glibc 或软浮点镜像不能使用，
大小、md5 与 ABI 见 `MANIFEST.txt`。其余依赖（alsa、opus、speex、sqlite、openssl、厂商多媒体库等）原版 DA 镜像本来就有，
名称、大小、md5 与所属的包见 `MANIFEST.txt` 的 requires 段。
FFmpeg 的源码与构建资料不在本仓库：上游 `ffmpeg-3.4.5.tar.xz`
（sha256 `741cbd6394eaed370774ca4cc089eaafbc54d0824b9aa360d4b3b0cbcbc4a92c`）在 `8215_linux` 仓库的
`da_tree_126/buildroot/dl/ffmpeg/`，Buildroot 2019.02 的补丁、配方、本产品的 FFmpeg 选项 `CONFIG.txt`
与重编核对脚本在 `8215_linux` 的 `tools/dev/ffmpeg/`；合成 `libffmpeg.so` 的规则在 `musicplayer` 包的 `ffmpeg/`。
产品 defconfig 需打开 `BR2_PACKAGE_FFMPEG` 并与 `CONFIG.txt` 一致。
其余 DA 配置改动在 `8215_linux` 仓库的 `da_tree_126/`，用 `tools/dev/apply_da_music.sh` 装到 DA 树。
SDK 整包构建时以 `musicplayer` 包（`source/packages/application/musicplayer`）构建的为准，
安装在 `out/staging/usr/lib`，板上位于 `/usr/lib`。
板上要让音乐可用，需把 `hal/music/` 下的库装到 `/usr/lib`（DA 的 `lib_mw.mk` 安装，或由 `musicplayer` 包编出）。
glibc 2.34 以前的工具链链接时需加 `-ldl`；musl 的 `dlopen` 在 libc 内，无需额外参数。
调试时可关闭该模块：`make MW_BUILD=exe EXTRA_INCFLAGS=-DMW_MUSIC_ENABLE=0`。

在当前目录打开 cmd 或 PowerShell，通过 adb 推送运行：

```
# 1. 推送文件到设备
adb push mw_app /tmp/

# 2. 添加可执行权限
adb shell chmod +x /tmp/mw_app

# 3. 运行
adb shell /tmp/mw_app
```

## 3. 产物形态（MW_BUILD）

| MW_BUILD | 产物            | 说明                                   |
|----------|-----------------|----------------------------------------|
| lib      | lib_mw.a        | 默认；仅静态库，buildroot 走此路径      |
| exe      | mw_app          | 仅独立调试进程                         |
| all      | lib_mw.a mw_app  | 两者都编                               |

切换 `MW_BUILD` 前务必先 `make clean`：`build/*.o` 不感知选项变化，否则会混链。
