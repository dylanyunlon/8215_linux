# 接入、构建与运行

本文说明如何构建 `libhcn_music_hal.so`、如何在应用里使用它、板上需要什么、出问题怎么查。接口本身的细节见 `API_hal_music.md` 和 `API_music_mw.md`。

---

## 1. 交付物与位置

| 内容 | 源码位置（仓库内） | 编译产物 / 板上位置 |
|---|---|---|
| `hal_music.h`（公共头） | middleware：`hal/include/hal_music.h` | 随 `lib_mw` 安装到 `staging/usr/include/mw/` |
| `music_mw.c` / `music_mw.h` | middleware：`module/music/` | 编进 `lib_mw.a`（静态库） |
| hal 实现（`hal_music*.cpp`） | `source/packages/application/musicplayer/hcn_music_hal/` | 编进 `libhcn_music_hal.so` |
| 音频引擎（第三方 BSD-3） | `source/packages/application/musicplayer/awtk_app/src/hcn_audio/` | 编进 `libhcn_music_hal.so`，不对外暴露 |
| `libhcn_music_hal.so` | — | staging：`sysroot/usr/lib/`；板上：`/usr/lib/` |
| `hcn_music_probe`（测试程序） | `hcn_music_hal/hcn_music_probe.c` | 板上：`/usr/bin/hcn_music_probe` |

middleware 仓库里只有 `hal_music.h`、`music_mw.c/.h` 和几处接入改动，**没有任何第三方源码**，第三方代码全部在 `.so` 里。

---

## 2. 构建 libhcn_music_hal.so

### 2.1 随 musicplayer 包一起构建（Buildroot）

`musicplayer` 包的 `Makefile` 有一个开关 `HCN_MUSIC_HAL_BUILD`，默认为 `0`，即不影响原有 `libmusicplayer.so` 的构建。设为 `1` 时多编出 `hcn_music_hal/libhcn_music_hal.so`。

`musicplayer.mk` 需要五处新增（在 `MUSICPLAYER_MAKE_OPTS` 里加开关，在构建和两个安装命令里加行）：

```make
MUSICPLAYER_MAKE_OPTS = \
	HCN_MUSIC_HAL_BUILD=1 \
	...

define MUSICPLAYER_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) $(MUSICPLAYER_MAKE_OPTS) all
	-$(TARGET_MAKE_ENV) $(MAKE) -C $(@D)/hcn_music_hal probe CC="$(TARGET_CC)" SYSROOT_DIR=$(STAGING_DIR) TOPDIR=$(TOPDIR)/..
endef

define MUSICPLAYER_INSTALL_STAGING_CMDS
	...
	$(INSTALL) -m 0755 -D $(@D)/hcn_music_hal/libhcn_music_hal.so $(STAGING_DIR)/usr/lib/libhcn_music_hal.so
endef

define MUSICPLAYER_INSTALL_TARGET_CMDS
	...
	$(INSTALL) -m 0755 -D $(STAGING_DIR)/usr/lib/libhcn_music_hal.so $(TARGET_DIR)/usr/lib/libhcn_music_hal.so
	-$(INSTALL) -m 0755 -D $(@D)/hcn_music_hal/hcn_music_probe $(TARGET_DIR)/usr/bin/hcn_music_probe
endef
```

其中前面带 `-` 的两行（探测程序）失败不会中断构建；`.so` 本身的构建和安装失败会中断。

整编前需要清掉旧的构建目录，让包重新同步源码：

```sh
rm -rf out/build/ac83xx/musicplayer-*
```

### 2.2 单独构建

在 `hcn_music_hal/` 目录里：

```sh
make CXX=<交叉 g++> HAL_MUSIC_HW=0
make check CXX=<交叉 g++>
make probe CC=<交叉 gcc> SYSROOT_DIR=<sysroot>
make clean
```

交叉编译时需要通过环境变量传入 sysroot：

```sh
CXXFLAGS="--sysroot=<sysroot>" LDFLAGS="--sysroot=<sysroot> -L<sysroot>/usr/lib" make CXX=<交叉 g++>
```

| 变量 | 默认 | 说明 |
|---|---|---|
| `TARGET_NAME` | `hcn_music_hal` | 输出文件名为 `lib$(TARGET_NAME).so` |
| `TOPDIR` | 向上 5 级目录 | DA 树根目录 |
| `HAL_INC` | `$(TOPDIR)/source/vendor/hcn/middleware/hal/include` | `hal_music.h` 所在目录 |
| `APP_SRC` | `../awtk_app/src` | 引擎源码的上级目录 |
| `ENGINE_SRC` | `$(APP_SRC)/hcn_audio` | 引擎源码目录 |
| `HAL_MUSIC_HW` | `0` | 是否编入硬解后端 |
| `STRIP_ALL` | `1` | 链接时去符号 |
| `EXTRA_INCFLAGS` | 空 | 额外的编译参数 |

`make check` 会检查库的导出符号：必须全部以 `hal_music_` 开头，否则失败。

编出的库依赖：`libavformat.so.57`、`libavcodec.so.57`、`libavutil.so.55`、`libswresample.so.2`、`libasound.so.2`、`libz.so.1`、`libatomic.so.1`、`libstdc++.so.6`、`libgcc_s.so.1`，以及 musl 的 `libc.so`。

---

## 3. 在应用里使用

### 3.1 直接使用 hal

```sh
<交叉 gcc> --sysroot=<sysroot> -std=gnu11 -I<staging>/usr/include/mw -o app app.c -lhcn_music_hal
```

运行时库在 `/usr/lib/`，程序里用 `hal_music.h` 的函数即可，见 `API_hal_music.md`。

### 3.2 使用 music_mw

1. 编译 `lib_mw.a` 时打开开关：在 `dev_config.h` 里把 `MW_MUSIC_ENABLE` 默认值改为 `1`，或编译参数加 `-DMW_MUSIC_ENABLE=1`。
2. 应用链接 `lib_mw.a` 的同时加上 `-lhcn_music_hal`。
3. 包含 `music_mw.h`，调用 `music_mw_*`，见 `API_music_mw.md`。

`MW_MUSIC_ENABLE=1` 而链接时没有 `-lhcn_music_hal`，会报 `hal_music_*` 未定义引用。

---

## 4. 支持的格式

软解后端使用 FFmpeg 3.4.5，Buildroot 里**只开了解码**，并限定了列表（`defconfig`）：

| 类别 | 内容 |
|---|---|
| 解码器 | `mp3`、`mp3float`、`aac`、`flac`、`vorbis`、`wav`、`pcm_s16le`、`pcm_s24le`、`pcm_s32le`、`pcm_f32le`、`wmav1`、`wmav2`、`alac` |
| 解复用器 | `mp3`、`aac`、`flac`、`ogg`、`wav`、`asf`、`mov`、`avi` |
| 解析器 | `mpegaudio`、`aac`、`flac`、`vorbis` |

对应的常见文件：mp3、aac、flac、ogg（Vorbis）、wav、wma、m4a（AAC、ALAC）、avi 中的音频。

**不支持**：opus、ape、ac3、dts 等不在上表的格式，播放时会以 `HAL_MUSIC_EV_ERROR` 报告。以上以 `defconfig` 为准，增减格式需要改 `defconfig` 并重编 FFmpeg。

---

## 5. 音频输出

- 输出设备固定为 ALSA 的 `plughw:0,0`，`hal_music_cfg_t.audio_dev` 当前不生效。
- 解码输出 float，交给 `plughw` 转换；设备不接受 float 时回落到 S16_LE。
- **设备是独占使用的**：如果界面进程或其他程序正在占用声卡，打开会失败。表现为日志出现 `cannot open audio device after retries`，数秒后收到 `HAL_MUSIC_EV_ERROR`（`-4`）。

---

## 6. 测试程序 hcn_music_probe

直接调用 `hal_music`，用来在板上确认软解能出声。

```sh
hcn_music_probe <音频文件> [最长秒数]
```

流程：打印 ABI 与后端、开始播放；约 3 秒时暂停，4.5 秒时恢复，6 秒时跳到 1000 ms；收到 `FINISHED` 或 `ERROR`，或到达最长秒数时结束。

输出里关键的几行：

```
abi_ok=1 backends_built=0x2
backend=sw
play rc=0 backend=sw
[   123 ms] state=1
pause rc=0 pos=... dur=...
resume rc=0
seek rc=0
result: finished=... error=... last_pos=... state=...
```

退出码：只有收到 `FINISHED` 且没有错误才是 `0`。播放长歌时在达到最长秒数前不会 `FINISHED`，此时 `finished=0 error=0` 也表示正常，以听到声音、没有 `ERROR` 为准。

**测试前先停掉占用声卡的界面进程**：

```sh
kill $(pidof hcn_application)
sleep 1
hcn_music_probe /media/usb0/a.mp3 20
/etc/init.d/S01hcn_application start
```

---

## 7. 验证情况

| 项目 | 状态 |
|---|---|
| ARM 交叉编译，导出符号检查 | 通过 |
| 整编镜像包含 `.so` 与探测程序，依赖库齐全 | 通过 |
| `music_mw` 逻辑（四种播放模式、上一首、硬解转软解重试），模拟 hal，ASan 与 UBSan | 通过 |
| hal 层（自然播完、主动停止、出错、关闭），TSan | 通过 |
| 真实引擎在宿主机上解码一个 wav | 通过 |
| 设备打不开时的超时与出错上报 | 通过（宿主机上无声卡） |
| **板上真实声卡播放** | **以板上测试为准** |
| 硬解后端 | 未编入，未验证 |

---

## 8. 排错

| 现象 | 原因与处理 |
|---|---|
| `hal_music_abi_check` 返回 0 | 头文件与 `.so` 版本不一致，重新同步两边 |
| 运行时 `libhcn_music_hal.so: cannot open shared object file` | `.so` 没装到 `/usr/lib/`；检查镜像，或 `LD_LIBRARY_PATH` |
| 链接时 `undefined reference to hal_music_*` | 没加 `-lhcn_music_hal`，或 `-L` 路径不对 |
| `hal_music_open` 返回 `HAL_MUSIC_ENOTSUP` | `backend` 指定了 `HW`，而库没有编入硬解 |
| 播放后数秒收到 `ERROR(-4)` | 声卡被占用或打不开，先停掉其他占用声卡的进程 |
| `play` 返回 0 但随后 `ERROR` | 文件打不开或格式不在第 4 节列表里 |
| 播完一首后不自动切歌 | `music_mw` 的事件队列满了导致内部事件被丢，日志里找 `queue full`；让回调更快返回 |
| 在回调里调用 `hal_music_play` 后卡死 | 违反了 `API_hal_music.md` 第 5.2 节，改成投递到自己的线程 |

---

## 9. 许可

`libhcn_music_hal.so` 里包含 BSD-3-Clause 许可的音频引擎（目录 `hcn_audio/`，原名 musikcube），**随 `.so` 分发时必须同时提供 `NOTICE` 里的版权声明**。`NOTICE` 位于 `awtk_app/src/hcn_audio/NOTICE`。

`libhcn_music_hal.so` 自身不含 GPL 代码，它动态链接的 FFmpeg、ALSA、musl、libstdc++ 等系统库的许可，由整机的许可清单另行处理。GPL 许可的 cmus 代码（`hcn_tag/`）链进的是 `libmusicplayer.so`，不在本库里。

---

## 10. 版本与兼容

- ABI 版本 `HAL_MUSIC_ABI_VERSION = 1`。
- 新增函数不改变已有函数的行为；`hal_music_cfg_t` 只在末尾追加字段，调用方必须填写 `size`。
- 不兼容的修改才会提升 ABI 版本，启动时用 `hal_music_abi_check` 检测。
