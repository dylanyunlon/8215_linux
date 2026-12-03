# 音乐模块进 middleware：Gerrit 状态与 DA 原版核对（2026-12-02）

## Gerrit（autoapps/YB/middleware，分支 AC8215E，基线 5b09ee4）

music_mw 链上的提交：hal_music 引擎接口层、本地音乐模块业务层、对外接口、接入本地音乐模块（86262）、音乐引擎预编译库，之后是 86357：

`[feat][mw][music]: 运行时加载音乐引擎库，随带libffmpeg.so并更新预编译库`（8 个文件：`hal_music.c`、`hal_music.h`、`hcn_music_mw.c`、`readMe.md`、`MANIFEST.txt`、`libmusicplayer.so`、`libhcn_music_db.so`、`libffmpeg.so`）

推送规则：
- `git push origin HEAD:refs/for/AC8215E`，不加 `%wip`。
- 标题 `[类型][mw][模块]: 短标题`，类型只用仓库里出现过的 feat/fix/refactor/improvement/docs；正文 `[升级方式]OTA升级`、`[重点验证项]...`；`Change-Id` 由 Gerrit 的 commit-msg 钩子补。
- 只放正常开发代码和 `.so`，不放测试、脚本、补丁、第三方源码；新增代码不带注释；换行保持原样。
- 提交人用 `git config user.name/user.email`；只 amend 自己的提交，HEAD 必须在 Gerrit 最新提交上。
- `lib_mw.mk` 和音乐界面不推。

## 本次随带的库（musl 硬浮点 ARM）

| 库 | 大小 | md5 |
|---|---|---|
| libmusicplayer.so | 274068 | d4c8161d6cfc1ee8368b977b6b70b469 |
| libhcn_music_db.so | 17808 | 6a3dedfa683d052e1874d5eb63ea7e3c |
| libffmpeg.so | 5063084 | 7d8d510a61681956a5971f48a23fdce3 |

`libffmpeg.so` 由 FFmpeg 3.4.5 的 libavformat、libavcodec、libswresample、libavutil 四个静态库合成，只导出 `av*`、`swr*`。其余 22 个依赖不随带，名称、大小、md5、所属包见 `MANIFEST.txt`。

## 同事的 DA 树核对（/work2/caiwu/YunTonDaSpace）

| 项 | 结果 |
|---|---|
| C 库 | musl，`ld-musl-armhf.so.1`，`BR2_ARM_FPU_NEON_VFPV4=y`，与 AC8215_DA 相同 |
| FFmpeg | defconfig 与 out/.config 都没有，原版 DA 不带 FFmpeg |
| musicplayer 包 | 不存在 |
| ac83xx_defconfig | 129 行 3529 字节，与 da_min.tgz 的原版只差第 112 行 `LVGL_HOME` 由 `=y` 改为 `=n`（替换后 md5 970ed087… 一致） |
| lib_mw.mk | 2eb5406f91d8bbd860da1f9b45ac0fb4，与推导的原版一致 |
| alsa-plugins.mk | b39ec3919cd2519cc6f87269c9d39b43，与清单一致 |
| ffmpeg.mk | 298a116cc3ed4ca7b47e5e876feb860a，与 Buildroot 2019.02 一致 |
| atc_lib.a | 129f1bfec7cb354040104c6e734aeca2，DA 原版（有问题的那份） |
| hcn_application.mk | fe552d86c034d761b4cd7690879428f7，与 da_min 的 8b59dd14… 不同；依赖多了 `libsettings_atc`，文件时间与解包时间相同，应是另一批 DA 交付，`apply_da_music.sh` 在这棵树上会报冲突，不要强装 |
| middleware | 停在 6cd7491（旧的第 5 个提交），本地只有 `dev_config.h` 的 `MW_MUSIC_ENABLE` 改动 |

main 分支（8215E）的 defconfig 是 glibc，musl 硬浮点来自 DA 交付，库只适用于 DA 这一类镜像。

## 待办

- 同事树用 `refs/changes/57/86357/1` 重新整编，验证原版 DA 加 Gerrit 的 mw 能编过、链得过（还原 `dev_config.h`）。
- 86357 的板上验证：各格式播放、串口无 `engine unavailable`、扫描后播放与收藏。
- #64 扫描期间点播放崩溃、#65 音频焦点、#66 真实栈测试偶发失败。
- `libmusicplayer.so` 含 GPL 的 hcn_tag，进公司仓库前需有权判断的人确认。
- `musicplayer` 包自己声明 FFmpeg、alsa-lib 依赖并检查格式清单。
- 镜像里残留 `libhcn_music.so`、`libhcn_music_hal.so`，下次出镜像时清理。
