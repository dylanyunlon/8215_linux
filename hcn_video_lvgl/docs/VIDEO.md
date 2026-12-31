# 本地视频播放

## 分层

| 层 | 位置 | 内容 |
|---|---|---|
| 引擎 | `source/packages/application/videoplayer` | `libvideoplayer.so`：硬解（厂商 `libmsdkclient`）、软解（私有静态 FFmpeg 3.4.5）、打开前探测与自动回退、不支持原因 |
| 适配层 | `hcn_video_lvgl/adapters/media/video` | 扫描、播放列表、循环模式、行车限制、拔卡处理、`media_video_*` 接口 |
| 页面 | `hcn_video_lvgl/lvgl/lvgl_app/screens` | `ui_Video`（列表页、播放页、行车限制页）、`video_app`（Gerrit 接线） |
| 板上测试 | `tools/board` | 样片生成、按编码/分辨率/帧率/码率的矩阵脚本 |

## 后端选择

1. `video_player_open` 用 FFmpeg 探测容器、编码、分辨率、帧率、码率。
2. 按 `VideoPlayerConfig` 里的硬解/软解能力表判断，自动模式优先硬解。
3. 硬解创建失败、打开失败、启动失败时回退软解，硬解的错误不对外上报。
4. 两边都不行时，`VideoReason` 给出具体原因：分辨率、码率、帧率、编码、档次、音频编码、没有视频流等。

厂商守护进程只把不支持的原因打到日志，不经回调下发，所以原因来自引擎自己的探测。

## 硬解与软解的切换（对照 Android 参考）

参考代码在 `android_ref/autoapps/AutoMediaPlayer`：`MediaPlayerModel` 持有平台播放器 `HCorePlayer`（硬解）和 `VitamioPlayer`（FFmpeg 软解），用 `mSoftCodeFlag` 记录当前走哪边；`LocalService` 处理切曲、断点和文件不存在；`VideoUI` 负责 SurfaceView、黑屏页和提示。

| 参考里的做法 | 这里的实现 |
|---|---|
| 打开或启动时硬解报不支持，`MediaPlayerModel` 停硬解、设 `mSoftCodeFlag`、把文件交给 Vitamio | `video_player_open`、`video_player_play` 失败时回退软解，硬解的原因不对外上报 |
| 播放中硬解报错，`HCorePlayer.onHandleError` 延迟 1 秒（等资源释放）再走软解 | 引擎的切换线程：厂商回调线程只记标记，1 秒后在切换线程里停硬解、开软解、seek 到原位置、恢复暂停状态。`HCN_VIDEO_FALLBACK_MS` 可调 |
| `checkSpecialMediaErrorInfo`：存储已经拔掉时不切软解 | 切换前 `access()` 文件，不在就上报原错误（通常是 `server_died`） |
| 软解不能用（Vitamio 未空闲、内存低）时走“播放完成”切下一曲 | 软解也不能放时引擎报 `ERROR`，适配层记为跳过并切下一个，单曲循环、单文件、整表都失败时停下 |
| Vitamio 遇到不支持的音频（862）只提示，画面继续 | 软解清单外的音频编码不再拒绝文件，只播画面，上报 `audio_codec`，页面提示“音频不支持，仅播放画面” |
| 不能拖动（`MEDIA_INFO_NOT_SEEKABLE`）只提示 | 上报 `seek_unsupported`，快照的 `reason_seq` 让每次被拒都能再提示 |
| `EVENT_CHANGE_SURFACE_VIEW_TARGET`、黑屏页 | 后端离开软解或换文件时隐藏软解画布，露出视频层 |
| `writeMediaTime`/`readMediaTime`：按文件记断点，播完写 0 | 适配层按文件记最近 16 个断点，切到别的文件时保存，播完清零，只在内存里，重启清空 |
| 连续 3 次文件不存在触发扫描 | 文件不存在时不打开引擎直接跳过，连续 3 个时下一次 `media_video_poll` 重新扫描 |
| `VideoPlaylistEx`：顺序、单曲、随机 | `media_video_playlist.c`，随机模式另有历史，上一首能退回去 |

没有照搬的：参考里 `.rm .rmvb .mpg .vob` 直接走软解。这里 MPEG-2 板上已验证硬解能放，私有 FFmpeg 也没有 RealVideo 解码器，所以仍按探测结果选后端。

板上检查切换：`sh board_video.sh switch <硬解能放的文件> 3 12`，播到第 3 秒杀掉 `mediaplayerserver`，看 `VERDICT`。守护进程会被 `S49mediaplayer` 拉起来。

## 软解画面

默认 `VIDEO_SOFT_SINK_FRAME`：引擎把 RGB565 帧交给 `media_video_set_frame_sink` 的回调，页面用画布显示。
软解不再有写 surface 的路径：板上验证过，厂商 overlay 的缓冲区每个只有 4096 字节，是参数描述块，不是帧内存，写入会越界崩溃。`VIDEO_SOFT_SINK_SURFACE` 现在直接返回 `surface` 错误。

## 视频层与 LVGL

硬解输出是独立的 overlay 图层（z=3），不受 LVGL 绘制影响。适配层在开始播放时显示、停止/拔卡/行车限制时隐藏。
播放页把 LVGL 屏幕和底层都设为透明（`open_hole`），离开时恢复。overlay 在 LVGL 之上还是之下需要在板上确认。

## 行车限制

- 停车信号 `VS_SIGNAL_PARKING`，由 `video_app.c` 的 `is_parked` 读取。
- 变为不可观看后 600 ms 生效，变为可观看后 1000 ms 恢复，抖动不触发。
- 生效时暂停、隐藏视频层、拒绝新的播放请求（`-EACCES`）。
- `media_video_set_driving_watch(true)` 允许行车观看。

## 拔卡

`media_video_storage_event(false, mount_point)`：立即停止并关闭文件、移除该设备的条目、丢弃正在进行的扫描，正在打开的文件不会再开始播放。
车载服务这版头文件没有存储订阅接口，`video_app.c` 轮询 `vs_storage_get_mounts` 做差分；也提供了符合 `vs_storage_cb_t` 的 `hcn_video_app_storage_event`。

## 音频焦点

视频复用 `VS_AUDIO_FOCUS_LOCAL_MUSIC` 和 `VS_AUDIO_SOURCE_LOCAL_MUSIC`。厂商守护进程只有一个播放器，音乐硬解和视频不能同时用，
`hcn_video_app_register(release_other_sources)` 的参数传 `media_music_select(false)` 的包装。

## Gerrit 集成步骤

1. `adapters/media/CMakeLists.txt` 末尾加 `add_subdirectory(video)`，设置 `HCN_APP_VIDEO_USE_SDK=ON`。
2. 把 126 上编出的 `libvideoplayer.so` 放进 `adapters/media/sdk/video/lib/`；`sdk/video/include/video_player.h` 必须和引擎头文件一致（测试会检查）。
3. `lvgl_app` 的 CMake 加入 `screens/ui_Video.c`、`screens/video_app.c`，字体沿用 `music_font_20/32`。
4. 应用启动时调用 `hcn_video_app_register(...)`，主页入口用 `displayfocusmanager_open_app(APP_VIDEO)`。

## 测试

```
sh source/packages/application/videoplayer/tests/run_tests.sh            # 引擎，FFPREFIX=<FFmpeg 3.4.5 前缀> 时加跑命令行冒烟
sh hcn_video_lvgl/adapters/media/tests/run_tests.sh                      # 适配层，FFPREFIX 设了会跑 dlopen 端到端
bash hcn_video_lvgl/tools/video_ui_harness/run_tests.sh                  # 页面，主机无头 LVGL 9.3.0，SAN=1 加 ASan/UBSan
```

私有 FFmpeg 主机构建：

```
FFMPEG_TARBALL=<ffmpeg-3.4.5 源码包> FFMPEG_OUT=/tmp/ff345 FFMPEG_EXTRA="--disable-asm --disable-yasm" \
  sh source/packages/application/videoplayer/ffmpeg/build_ffmpeg.sh
```

## 板上校准

```
sh tools/board/gen_video_matrix.sh /tmp/video_matrix full      # 主机上生成样片，拷到 SD 卡
sh /data/board_video_matrix.sh /media/ext_sdcard2/matrix hw 4  # 板上，输出每种编码能播的最大分辨率、帧率、码率
sh /data/board_video_matrix.sh /media/ext_sdcard2/matrix soft 4
```

用 `SUMMARY` 行的结果改 `video_player_config_default` 里的 `hw_limits`、`soft_limits`。

## 板上验证结果（镜像库 md5 6c4f9e5a，守护进程全程稳定）

| 容器 | 编码 | 硬解 | 软解 |
|---|---|---|---|
| mp4、mov、3gp、flv、mkv、ts | H.264 到 1080p | 通 | 480p 以内约 30 fps |
| avi | MPEG-4 480p | 通 | 通 |
| mpg（PS） | MPEG-2 480p | 通 | 探测不完整，不放行 |
| webm | VP8 480p | 通，硬解不支持 seek | 通，约 29 fps |
| asf | WMV2 480p | 硬解的 WMA 音频报错，自动回退软解 | 通 |
| mp4 | HEVC 720p | 守护进程拒绝，已移出硬解名单 | 无 |

没有样片验证的扩展名：rm、rmvb（厂商库里有 RealVideo 解码器，无法生成样片）、vob、m4v、mpeg、wmv（容器与上表相同）。

软解上限定在 854x480@30：720p 的 H.264 只有 3 到 4 fps，seek 后要从上一个关键帧重新解码，480p 以上走硬解。

## 软解的时间花在哪里（板上，720p H.264，旧版）

统计 `STATS` 显示一帧转换缩放平均 48 ms，是通用 swscale 路径（日志：no accelerated colorspace conversion from yuv420p to rgb565le），解码线程反而只占约 52%。
现在 YUV420 到 RGB565 或 BGRA 走自己的转换器（最近邻缩放，按内容选 BT.601 或 BT.709，支持全范围），其它像素格式才回落到 swscale。

软解的内存上限：板子总共 154 MB，1080p 软解会被低内存杀进程，所以 1080p 只走硬解。

## 软解的颜色转换

`video_convert.cpp`：YUV420 到 RGB565 或 BGRA，最近邻缩放，按内容选 BT.601 或 BT.709 和是否全范围。ARM 构建（`-mfpu=neon`）走 NEON 路径：先按源分辨率顺序转换一行，再做水平最近邻缩放；没有缩放时直接写目标缓冲区。主机没有 NEON，测试用 Intel 的 NEON_2_SSE.h 把同一份代码在 x86 上跑起来，与标量实现和双精度参考值对照：`NEON_SSE=/path/to/dir sh tests/run_tests.sh`。
板上用 `video_convert_bench` 量标量和 NEON 的耗时和最大差值。

## FFmpeg 版本

私有静态 FFmpeg 保持 3.4.5。试过升级到 n9.1：引擎和全部测试（96、116、26077、199 项和命令行冒烟）对着 n9.1 都能编、都通过，所以以后要升只需要换源码包、去掉 `--disable-postproc`；但 H.264 的 ARM NEON 汇编在 3.4.5 里早就有了，升级对软解速度预期只有个位数百分点，没有测出收益，所以没有升。
需要注意的是安全面：3.4.5 是 2018 年的版本，解析的又是 SD 卡或 U 盘上任意来源的媒体文件，之后上游修了很多解析类的漏洞。这是以后升级的理由，不是性能。

`video_decode_bench`：同一份源码，在板上量纯解码速度，不含转换和渲染：

```
video_decode_bench <file> [frames]
```

输出 5 种配置的帧率和 CPU 占用：1 线程、2 线程、跳过非参考帧、关环路滤波加快速模式、二者同时。

## 软解的降级级别

| 级别 | 做法 | 什么时候 |
|---|---|---|
| 0 | 完整解码 | 宽乘高不超过 `soft_fast_pixels`（默认 50 万，854x480 是 41 万）且不迟到 |
| 1 | 关环路滤波加快速模式，不丢帧 | 大分辨率从一开始就用，或者迟到超过 150 ms |
| 2 | 再加跳过非参考帧 | 迟到超过 400 ms |

板上实测（FFmpeg 3.4.5，720p，2 线程）：完整解码 19 fps，关环路滤波加快速模式 32.5 fps。迟到恢复后一级级退回到起始级别。命令行 `-L <像素数>` 可以改阈值，0 表示关闭。
`video_decode_bench` 现在同时报每秒输出帧数和按时间戳算的实时倍数，跳过帧的配置也能比较。

## 软解的降级和优先级（板上实测 720p H.264，FFmpeg 3.4.5，NEON 开）

`video_decode_bench` 实测：1 线程 14.1 fps，2 线程 19.0 fps，2 线程加关环路滤波和快速模式 32.5 fps，跳过非参考帧对这个码流没有作用（帧数不变）。所以环路滤波是最大的开销。

降级级别：0 正常；1 关环路滤波加快速模式；2 再加跳过非参考帧。像素数超过 `soft_fast_pixels`（默认 50 万）的视频一开始就在第 1 级，迟到超过 150 ms 升到 2 级以内，追上并稳定 1.5 秒后逐级恢复，但不低于起始级别。

软解默认上限放宽到 1280×720、30 fps、6000 kbps，作为硬解不能播时的兜底；这块板子（两个 A7，系统别的进程约占 0.7 个核）上 720p 软解大约能到 18 到 20 fps，音画同步靠丢帧保持。

解码线程（FFmpeg 的帧线程）和视频渲染线程降低优先级（nice +5 和 +3），音频线程不变，这样引擎跑在 hcn_application 进程里时不会把界面触摸饿住。打开解码器期间临时提高调用线程的 nice 值，打开后恢复。

## 硬解的边界和解码器活动检测（板上实测）

| 文件 | 结果 | `vdec` 中断计数 |
|---|---|---|
| H.264 1080p 30 fps | 通 | 约 205（7 秒） |
| H.264 1080p 60 fps | 通 | 约 411（7 秒），每帧一次中断 |
| H.264 1440p 60 fps | 守护进程在 4 毫秒内走完 Playing、Error、Stopped，`decoder_error` | 不涨 |
| H.264 4K 60 fps | 解码器没有启动，只放出音频，overlay 里留着开机动画最后一帧 | 不涨 |

所以硬解上限就是 1920x1088、60 fps，和默认上限一致。

厂商守护进程不发"第一帧已渲染"的通知（成功播放全程只有 `info 3` 即 seek 完成）。状态编号：0 暂停，1 播放，2 停止，3 错误。
改用 `/proc/interrupts` 里 `vdec` 那一行：硬解启动后最多等 2 秒（`HCN_VIDEO_IRQ_WAIT_MS` 可调），计数不增长就判定硬解启动失败，停止守护进程，报解码出错，能软解时回退软解。读不到这一行时（主机测试环境）功能关闭。测试用 `HCN_VIDEO_IRQ_FILE` 指向假文件。适配层在启动失败时关闭 overlay，不再留着旧画面。

## 探测的内存

探测不再为了取参数去解码视频：MP4、MKV、AVI 等文件头里已有编码、分辨率、声道和采样率时直接读头；头不全的容器才解码，只解关键帧并限制单线程。4K 文件探测的峰值内存增长从 35 MB（真实文件远多于此，板上被杀）降到 1 MB。
