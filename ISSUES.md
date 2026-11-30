# GitHub Issues — Knuth式审查 musicplayer/awtk_app vs android_ref/AutoMediaPlayer

> 审查人: Claude (以Knuth TAOCP作者视角)
> 日期: 2026-08-23
> 方法: 逐文件对比 `android_ref/autoapps/AutoMediaPlayer` Java代码 与 `source/packages/application/musicplayer/awtk_app` C代码
> 编译命令: `./allmake.sh -a nand-512-ddr-512 -d userdebug -m false`

---

## 总体能力评估

✅ **可以完成**：本项目AWTK C代码已覆盖Android AutoMediaPlayer的核心功能框架约70%。
现有代码架构清晰（music_app.h/c对应LocalService.java, music_ui.c对应MusicInfoLayout.java,
usb_monitor.c对应FileStorageState.java），数据结构设计合理。

⚠️ **不能在此虚拟机编译烧录**：`./allmake.sh` 需要在 192.168.0.126 整编机上运行。
该机器无公网，需通过 `scp -r ./ tanyunlong@192.168.70.17:/tmp/` 再从17机器推到126机器。

⚠️ **C++ vs C 问题**：`music_player.cpp` 使用了C++编写（因为libatcmediaplayer API是C++的），
但其他模块全部是C。当前架构是单开一个进程运行musicplayer，如果要使用C++就必须多进程,
数据结构跟C的设计完全不一样。**建议**: music_player.cpp保持C++包装层,但对外暴露纯C接口
（已经做了,通过music_player.h的`extern "C"`），不需要改为多进程。

---

## Issue #50: [P0/用户] 播放列表虚拟列表100首限制 — 超过100首的歌无法显示

**Android参考**: `MusicSongListAdapter` 使用 `RecyclerView` + `ViewHolder` 模式,
10000首歌只创建屏幕可见的~15个ItemView。
**当前实现**: `rebuild_playlist_view()` 中 `max_visible = count < 100 ? count : 100`,
硬限100个widget。超过100首的歌完全不可见不可选。
**用户影响**: USB盘有500首歌,用户只能看到前100首。
**系统影响**: 100个label widget在600px高度内实际只显示~17行(35px/行),剩余83个
在画面外但仍占内存+参与layout计算,性能浪费。
**修复方案**: 使用AWTK原生 `list_view_create()` + `list_item_creator` 虚拟滚动。
**文件**: `source/packages/application/musicplayer/awtk_app/src/music_ui.c`
**Android对照**: `MusicSongListAdapter.java` RecyclerView模式

---

## Issue #51: [P0/系统] scan_thread_func 中 folder_list/classification 写入无scan_generation保护

**Android参考**: `MediaFilePathScan.java` 使用 `mLoadingIndex.get() != nLoadingIndex` 原子检查。
**当前实现**: `build_folder_cache()` 和 `build_classification_cache()` 在scan线程中运行,
使用 `s_app.mutex` 保护。但如果用户快速拔插USB导致两个scan_thread同时运行,第二个线程的
`scan_device_async()` 会创建新的detached线程,两个线程同时执行 `music_scan_directory()` 
操作同一个 `dev->music_list`，造成data race。
**用户影响**: 快速拔插USB可能导致崩溃或列表乱序。
**系统影响**: data race → 未定义行为 → 可能写坏堆内存。
**修复方案**: 添加 `volatile int scan_generation` 到 `storage_device_state_t`,
每次 `scan_device_async()` 递增, `scan_thread_func` 每100个文件检查一次。
旧scan线程发现generation不匹配就退出。
**文件**: `music_app.c` scan_device_async / scan_thread_func
**Android对照**: `MediaFilePathScan.java` mLoadingIndex

---

## Issue #52: [P1/用户] 收藏夹列表点击无响应 — TODO未实现

**Android参考**: `MusicListLayout.java` 收藏列表点击会创建收藏子播放列表播放。
**当前实现**: `rebuild_favorite_list_view()` 中有注释 `/* TODO: Click to play from favorites playlist */`
但完全没有绑定click handler,用户点击收藏歌曲无任何反应。
**用户影响**: 收藏功能的核心交互断裂 — 可以收藏歌曲但不能从收藏列表播放。
**修复方案**: 添加 `on_fav_item_click()` handler,调用 `music_app_play()` 传入歌曲在
全量列表中的index,或者创建favorites子播放列表。
**文件**: `music_ui.c` rebuild_favorite_list_view()

---

## Issue #53: [P1/系统] folder_list音乐列表container在play_folder后内存泄漏

**Android参考**: `MusicPlaylistEx` 使用ArrayList引用,GC自动回收。
**当前实现**: `music_app_play_folder()` 创建 `music_list_create(src->count)` 临时列表,
拷贝匹配的items后调用 `music_player_set_playlist()`,然后 `music_list_destroy(folder_list)`。
但如果 `music_player_set_playlist()` 内部是浅拷贝(只保存指针),destroy后player持有悬空指针。
如果是深拷贝,那folder_list destroy是正确的。**需确认**: `music_player_set_playlist()` 
是深拷贝还是浅拷贝 — 查看 `music_player.cpp` 实现。
同样的问题出现在 `music_app_play_group()` 和 `music_app_restore_full_playlist()`。
**系统影响**: 如果是浅拷贝 → use-after-free → 崩溃。
**文件**: `music_app.c` music_app_play_folder / music_app_play_group

---

## Issue #54: [P1/用户] Album/Artist组列表点击只播放第一首,无法选择组内具体歌曲

**Android参考**: `AlbumListLayout.java` 点击专辑名展开歌曲列表,
再点击具体歌曲开始播放。
**当前实现**: `on_group_item_click()` handler传入 `item_index=0`(写死),
无论用户点击哪个专辑/艺术家,都只播放该组的第一首歌。
应该先展开为歌曲列表视图,让用户选择组内歌曲。
**用户影响**: 专辑/艺术家浏览体验不完整,缺少二级展开。
**修复方案**: 
1. 点击组item → 展开该组的歌曲列表(rebuild list为组内歌曲)
2. 点击歌曲item → `music_app_play_group(group, selected_index)`
3. 添加"返回"按钮回到组列表
**文件**: `music_ui.c` on_group_item_click / rebuild_group_list_view

---

## Issue #55: [P1/系统] build_folder_cache 中 O(n*m) 去重性能问题

**Android参考**: `MediaFilePathScan.java` 使用 `HashMap<String, List>` O(1) 查找。
**当前实现**: `build_folder_cache()` 对每个文件做 `O(m)` 线性查找去重,
总复杂度 `O(n*m)` 其中 n=文件数, m=文件夹数。10000首歌、500个文件夹时 = 500万次strcmp。
**系统影响**: 大USB盘扫描后build_folder_cache可能耗时数秒,阻塞scan线程。
虽然有mutex保护,但长时间持锁会阻塞UI线程的get_folder_list调用。
**修复方案**: 先对所有folder_path排序,然后相邻去重 → O(n*log(n))。
或者使用简单hash表。
**文件**: `music_app.c` build_folder_cache

---

## Issue #56: [P2/用户] 搜索功能无UI入口

**Android参考**: `MusicSearchFragment.java` 有搜索输入框+结果列表。
**当前实现**: `music_app_search()` API已实现,但 `music_ui.c` 中没有搜索按钮、
搜索输入框、搜索结果显示的任何widget。
**用户影响**: 用户完全无法使用搜索功能。
**修复方案**: 在Tab栏末尾添加"Search"tab或按钮,点击后显示
`edit_create()` 输入框 + 搜索结果list。
**文件**: `music_ui.c`

---

## Issue #57: [P2/用户] album_art 虽已提取但未显示在UI上

**Android参考**: `MusicInfoLayout.java` 左侧有专辑封面ImageView。
**当前实现**: `music_app_get_album_art()` 能从ID3v2提取APIC数据,
`load_album_art_for_current()` 会在track变化时加载,
但 `music_ui.c` 没有创建任何 image widget来显示这些数据。
**用户影响**: 没有专辑封面显示,视觉效果单调。
**修复方案**: 在music_ui_create中添加 `image_create()` widget,
在TRACK_CHANGED事件中用 `image_set_image_from_data()` 或写入临时文件后加载。
**文件**: `music_ui.c`

---

## Issue #58: [P2/系统] on_group_item_click 传递栈上group指针作为ctx可能悬空

**Android参考**: Java GC自动管理对象生命周期。
**当前实现**: `rebuild_group_list_view()` 中:
```c
widget_on(item, EVT_CLICK, on_group_item_click, (void*)&groups[i]);
```
`groups` 指针来自 `music_app_get_album_list()` 返回的 `s_app.album_groups.items`。
如果用户切换存储设备或rescan触发 `build_classification_cache()`,
`GroupArray` 可能realloc导致旧 `groups[i]` 地址失效。
此时已绑定的click handler的ctx指针悬空 → 点击崩溃。
**系统影响**: use-after-free → 段错误。
**修复方案**: 
1. 在widget的prop中存储group_index而非指针,click时从当前array查找。
2. 或者在 rebuild_group_list_view 时清理旧widget的event handlers。
**文件**: `music_ui.c` rebuild_group_list_view / on_group_item_click

---

## Issue #59: [P2/系统] StrPtrArray_push 使用了错误的参数类型

**当前实现**: `build_folder_cache()` 中:
```c
StrPtrArray_push(&s_app.folder_paths, (const char**)&dup);
```
`DARRAY_DEFINE(StrPtrArray, char*)` 定义的push函数签名应为 `push(arr, const char** item)`
其中 `item` 指向要拷贝的 `char*` 值。这里 `&dup` 是 `char**` 类型,
传入后 `memcpy(dest, item, sizeof(char*))` 会拷贝 `dup` 的值(即指针本身),这是正确的。
但如果 `StrPtrArray_push` 触发 realloc,`&dup` 仍有效(dup在栈上)。
**确认**: 此处逻辑正确,但代码阅读困难。建议添加注释说明。
**优先级**: P3 代码可读性

---

## Issue #60: [P1/用户] 歌词显示仅单行,无高亮滚动效果

**Android参考**: `LyricsView.java` 显示多行歌词,当前行高亮,其他行灰色,
随播放进度自动滚动。
**当前实现**: `music_ui.c` 中 `W_LBL_LYRICS` 只是一个244x100的label,
每次只显示当前行文本 `widget_set_text_utf8(lbl_lrc, lrc->lines[line_idx].text)`。
没有前后文歌词显示,没有高亮效果,没有滚动动画。
**用户影响**: 歌词体验与Android差距大,只显示一行文字。
**修复方案**: 
1. 改为显示3-5行(前2行+当前行+后2行),当前行用不同颜色
2. 使用AWTK的 `mutable_image` 或多label布局实现简单滚动
**文件**: `music_ui.c` APP_EVENT_POSITION_CHANGED lyrics部分

---

## Issue #61: [P2/系统] music_app_init 中若usb_monitor_start失败无错误处理

**Android参考**: `LocalService.onCreate()` 有try-catch包裹各初始化步骤。
**当前实现**: `usb_monitor_start()` 如果netlink socket创建失败(如权限不足),
返回-1,但 `music_app_init()` 没有检查返回值,继续运行。
此后 `usb_monitor_scan_existing()` 在monitor未启动时的行为未定义。
**系统影响**: 没有USB检测 → 不会发现已插入的设备 → 应用看起来正常但永远不播放。
**修复方案**: 检查返回值并log warning,或者回退到polling /proc/mounts。
**文件**: `music_app.c` music_app_init

---

## Issue #62: [P1/系统] 编译部署流程需补充scp推送步骤

**当前情况**: 
- 整编机 `192.168.0.126` 无公网,用户 `tanyunlong`, 密码 `hcn@2026`
- 跳板机 `192.168.70.17` 可SSH到126
- 编译命令: `./allmake.sh -a nand-512-ddr-512 -d userdebug -m false`
- 单编musicplayer_awtk应用: 参考 `source/vendor/autochips/proprietary/build/configs/package/application/musicplayer_awtk/musicplayer_awtk.mk`

**需要补充的步骤**:
1. 本地修改代码
2. `scp` 到 17 跳板机
3. 从 17 `scp` 到 126 整编机
4. SSH 到 126 执行 `./allmake.sh` 或单编
5. 从 126 取出 image 烧录

**文件**: `README.md` 需更新部署说明

---

## Issue #63: [P2/系统] music_player.cpp 的C++包装层线程安全性

**Android参考**: `MediaPlayerModel.java` 通过Handler机制确保所有播放操作在同一线程。
**当前实现**: `music_player.cpp` 暴露的接口被多线程调用：
- `music_player_set_playlist()` 从scan_done_main_thread_handler (AWTK main thread)
- `music_player_play()` 从main thread
- 内部callbacks从 libatcmediaplayer 的回调线程

`music_player.cpp` 内部是否有互斥保护需确认。如果 `set_playlist` 正在执行时
回调线程调用 `get_current_index()`，可能读到不一致状态。

**修复方案**: 在 `music_player.cpp` 内部添加mutex保护关键状态。
**文件**: `music_player.cpp`, `music_player.h`

---

## 编译状态

**当前**: ❌ 不能在此虚拟机编译烧录
- 虚拟机没有ARM交叉编译工具链
- 没有libatcmediaplayer.so等平台专有库
- 没有AWTK库

**要烧录需要**:
1. 将修改后的文件推送到 192.168.0.126 整编机
2. 在126上执行 `./allmake.sh -a nand-512-ddr-512 -d userdebug -m false`
3. 从 `out/` 目录取烧录image

---

## 总结: 按优先级排序

| Issue | 级别 | 简述 | 工作量 |
|-------|------|------|--------|
| #50 | **P0** | 播放列表100首限制 | 中(80行) |
| #51 | **P0** | scan线程无generation保护 | 小(30行) |
| #52 | **P1** | 收藏列表点击TODO未实现 | 小(20行) |
| #53 | **P1** | play_folder内存安全确认 | 需确认 |
| #54 | **P1** | Album/Artist无二级展开 | 中(60行) |
| #55 | **P1** | folder去重O(n*m)性能 | 小(20行) |
| #56 | **P2** | 搜索无UI入口 | 中(60行) |
| #57 | **P2** | 专辑封面不显示 | 中(40行) |
| #58 | **P2** | group_item ctx指针悬空风险 | 小(15行) |
| #60 | **P1** | 歌词仅单行无滚动 | 中(50行) |
| #61 | **P2** | usb_monitor失败无处理 | 小(5行) |
| #62 | **P1** | 部署流程文档 | 文档 |
| #63 | **P2** | music_player.cpp线程安全 | 中(30行) |

---

## #64 [P1] 扫描期间点击播放，hcn_application 崩溃（libhcn_music.so，fill_track）

**状态**: 已记录，暂不处理。扫描完成后播放完全正常。

**现象**: 新插入、缓存为空的 U 盘处于"正在扫描"时点击播放，应用 SIGSEGV 退出，界面看起来像卡死。

**证据**:
- aee 回溯：`#00 pc 0xb6870350 /usr/lib/libhcn_music.so+0x2350`，符号化落在 `fill_track`，是 `memset` 之后第一条读取源指针 `m` 的指令（`ldr ip,[r5,#776]`，776 = `MusicInfo` 内偏移 0x308）。
- 崩溃时进程同时打开两个 mp3 和 `/dev/snd/pcmC0D0p`，即正在播放。
- 同一时间系统自带 `mediascannerserver` 在报 `FAT-fs (sda1): fat_get_cluster: invalid cluster chain`，该 U 盘文件系统本身有错误。

**推断（未证实）**: "当前曲目"指针指向设备曲目 `std::vector` 内部。首次扫描时边追加边播放，数组重新分配，较大的旧缓冲区被 `munmap`，旧指针悬空；或者 `on_player_track` 把指针置空与读取发生竞争。该模式在原来的界面里同样存在，只是新界面读得更频繁。

**已做**: 外壳每次读取当前曲目只读一次指针，并确认它落在当前设备曲目数组范围内才解引用（commit `b322687b1`）。**未在板上验证。**

**未做**: 根因是扫描线程追加与界面读取之间没有同步，属于 `music_scanner` / `music_app` 既有设计，不在外壳内。

**复现条件**: 空缓存的 U 盘，扫描进行中点击播放；换一个文件系统正常的 U 盘做对照尚未做。

---

## #65 [P2] 音频焦点在板上未验证（音乐后端迁入中间件模块之后）

**状态**: 待验证，暂不处理。

**背景**: 本地音乐后端已迁入中间件（`module/music` + `hal/music`），界面经 `hcn_music_mw_*` 访问。主机上用真实 `audiofocusmanager.c` 跑 224 条断言全部通过，但音频焦点（来电、蓝牙音乐抢占后暂停，结束后恢复）没有在板子上测过。

**板上已验证（SD 卡，扫描完成后）**: 播放、暂停、自动切下一首、文件夹/专辑/歌手进入并播放、封面与封面流、收藏与搜索结果里的爱心、歌词、拔插 SD 卡后回到"未在播放"。

**待验证**: 播放中来电话 / 蓝牙音乐抢占 → 应暂停；结束后 → 应恢复。

**相关**: #64（扫描期间点击播放会崩）的加固也尚未在板上触发过。

---

## #66 [P3] 中间件音乐模块真实栈测试在"自带线程"模式下偶发失败（约 4%）

**状态**: 已记录，暂不处理。

**现象**: `module/music/test/run_stack_tests.sh` 的 ASan/常规模式下，"自带线程"那一遍约 4% 的运行会失败，失败项都在 `test_toggle_light_and_long_paths`（以及它前面的 `wait_track`）：播放 Song1 并切换收藏后，`favorite_get(p1)` 或状态里的收藏标志与预期不符。"手动轮询"那一遍累计 100 多次运行没有出现。

**已排除**: 与默认值、Makefile、注释清理无关（改动前后失败率相同）。"压力测试后等播放线程排空再继续"也没有改善失败率，因此不是简单的残留线程问题，已撤销该尝试。

**线索**: 失败时日志里同时出现别的曲目（Song2）的歌词/封面处理，说明测试里仍有来自前一个压力测试的 `play()` 异步线程在改写"当前曲目"。

**为什么暂不处理**: 板子上使用手动轮询，且用户不会在数秒内连续触发上千次 play；该竞争只在测试里人为制造的场景出现。
