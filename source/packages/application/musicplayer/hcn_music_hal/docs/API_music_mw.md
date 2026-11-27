# music_mw 接口说明

头文件：`music_mw.h`（middleware 的 `module/music/`）
实现：`music_mw.c`，编进 `lib_mw.a`（**静态库，不是 so**）
依赖：`libhcn_music_hal.so`（见 `API_hal_music.md`）

`music_mw` 在 `hal_music` 之上提供播放列表、播放模式、切歌策略、硬解失败转软解重试，以及 U 盘和 SD 卡插拔通知。

---

## 1. 开关与裁剪

| 宏 | 默认 | 说明 |
|---|---|---|
| `MW_MUSIC_ENABLE` | 0 | 在 `dev_config.h` 里定义。为 1 时编入真实实现并需要链接 `libhcn_music_hal.so`；为 0 时所有函数退化为 `static inline` 空桩 |
| `MW_MUSIC_MAX_PATH` | 512 | 列表项路径缓冲大小，含结尾的 `\0` |
| `MW_MUSIC_LIST_INIT_CAP` | 512 | 播放列表初始容量，不够时按 2 倍增长 |
| `MW_MUSIC_RETRY_SW` | 1 | 为 1 时，硬解后端出错会自动用软解重试同一首一次 |
| `MW_MSG_MANAGE_ENABLE` | 1 | 为 1 时才订阅 U 盘和 SD 卡插拔 |

`MW_MUSIC_ENABLE=0` 时：

- 类型、枚举、宏仍然可见，调用点不需要 `#if` 包裹。
- 空桩的返回值：控制类函数返回 `HAL_MUSIC_ENOTSUP`；`music_mw_playlist_count()` 返回 `0`；`music_mw_current_index()` 返回 `-1`；`music_mw_duration_ms()` 返回 `-1`；状态返回 `HAL_MUSIC_ST_IDLE`；后端返回 `HAL_MUSIC_BACKEND_NONE`。

`MW_MUSIC_ENABLE=1` 时，`mw_init()` 会在 `msg_manage` 初始化之后自动调用 `music_mw_init()`，应用层不必再调用（重复调用无害）。模块在 `mw_modules` 注册表里的名字是 `music`。

---

## 2. 类型

### 2.1 `music_mode_t`

| 值 | 含义 |
|---|---|
| `MUSIC_MODE_SEQUENTIAL` (0) | 顺序播放，自动播完最后一首后停止 |
| `MUSIC_MODE_REPEAT_ALL` (1) | 列表循环 |
| `MUSIC_MODE_REPEAT_ONE` (2) | 单曲循环（仅对自动切歌生效，见 4.2） |
| `MUSIC_MODE_SHUFFLE` (3) | 随机 |

### 2.2 `music_track_t`

```c
typedef struct {
    int32_t uid;
    char    path[MW_MUSIC_MAX_PATH];
} music_track_t;
```

列表项只保存标识和路径。`path` 必须是 UTF-8、以 `\0` 结尾、长度小于 `MW_MUSIC_MAX_PATH`。`uid` 由调用方定义，模块不使用它。

### 2.3 `music_event_t` 与 `music_info_t`

```c
typedef struct {
    int32_t  index;
    int32_t  duration_ms;
    int32_t  backend;
    uint8_t  scan_done;
    char     mount[128];
} music_info_t;

typedef void (*music_event_cb_t)(music_event_t ev, int32_t arg,
                                 const music_info_t* info, void* user);
```

| 事件 | `arg` | 含义 |
|---|---|---|
| `MUSIC_EV_STATE` (0) | `hal_music_state_t` | 播放状态变化 |
| `MUSIC_EV_TRACK` (1) | 列表下标 | 开始播放新曲目（`play`、`next`、`prev` 或自动切歌成功之后异步送达） |
| `MUSIC_EV_POSITION` (2) | 位置，毫秒 | 播放位置，约每 250 ms 一次 |
| `MUSIC_EV_LIST_END` (3) | 0 | 顺序模式下最后一首播完 |
| `MUSIC_EV_ERROR` (4) | `HAL_MUSIC_E*`（负值） | 播放出错且无法回退 |
| `MUSIC_EV_MEDIA` (5) | 1 插入，0 拔出 | 存储介质变化，挂载点在 `info->mount` |
| `MUSIC_EV_SCAN` (6) | 保留 | **当前版本不会触发** |

`music_info_t` 在每次事件时由模块填写：

| 字段 | 说明 |
|---|---|
| `index` | 当前列表下标，没有为 `-1` |
| `duration_ms` | 当前曲目总时长，未知为 `-1`（取事件送达时的值） |
| `backend` | 当前这首实际使用的后端，取值为 `hal_music_backend_t` |
| `scan_done` | 保留 |
| `mount` | 仅 `MUSIC_EV_MEDIA` 有内容，其余事件为空串 |

`MUSIC_EV_MEDIA` 只会上报 SD 卡和 USB 存储，其他类型的设备被忽略。

### 2.4 `music_scan_ops_t`

```c
typedef struct {
    int (*start)(const char* mount_point, void* user);
    int (*cancel)(void* user);
    void* user;
} music_scan_ops_t;
```

扫描和标签读取不在本模块里，由 `libmusicplayer` 提供。这个结构只是让 `music_mw` 能把"开始扫描"和"取消扫描"转发出去。

---

## 3. 线程模型

- `music_mw_init()` 内部起一个控制线程 `music_mw`。
- 所有事件回调都在这个控制线程里触发，回调**不持有**模块内部的锁。
- 回调只有一个订阅者，再次调用 `music_mw_set_callback` 会覆盖，传 `NULL` 取消。
- 其他函数可以从任意线程调用，内部串行。
- **回调必须秒返**，推荐只把事件拷贝后投递到自己的 UI 队列。事件队列深度为 64，投递不阻塞；队列满时事件会被丢弃，日志里打印 `music_mw: queue full`。位置事件最多，UI 来不及处理时最先挤满队列，**`MUSIC_EV_STATE` 和自动切歌所依赖的内部事件也会受影响**，所以回调慢是实际风险。
- 在回调里调用 `music_mw_*`：按实现分析不会死锁，但没有专门测试，建议转到自己的线程再调用。

---

## 4. 函数

### 4.1 生命周期

#### `int music_mw_init(void)`

初始化：校验 `hal_music` 的 ABI，打开 `hal_music`（`AUTO`），起控制线程，订阅插拔通知。幂等，重复调用返回 `0`。

| 返回 | 原因 |
|---|---|
| `0` | 成功 |
| `HAL_MUSIC_ENOTSUP` | `hal_music` 的 ABI 版本与头文件不一致 |
| `HAL_MUSIC_EINVAL` | 创建队列、信号量或线程失败 |
| 其他负值 | `hal_music_open` 的失败原因（如 `HAL_MUSIC_EDEVICE`） |

失败后其余函数仍然安全，会返回 `HAL_MUSIC_ESTATE`。

#### `void music_mw_deinit(void)`

取消订阅，关闭 `hal_music`（会停止播放），等待控制线程退出（最多 2 秒），释放播放列表。之后各函数返回 `HAL_MUSIC_ESTATE`，可以再次 `music_mw_init`。

#### `void music_mw_set_callback(music_event_cb_t cb, void* user)`

注册事件回调。

### 4.2 播放列表

#### `int music_mw_set_playlist(const music_track_t* tracks, int count)`

整体替换播放列表（拷贝）。

- `count == 0` 清空列表。
- `count < 0`，或 `count > 0` 而 `tracks` 为 `NULL`，返回 `HAL_MUSIC_EINVAL`。
- 内存不足返回 `HAL_MUSIC_EINVAL`，列表保持原样。
- 成功返回写入条数。
- 当前下标重置为 `-1`，随机池重置。
- **不会停止正在播放的曲目**；需要停止请先调用 `music_mw_stop()`。

#### `int music_mw_playlist_count(void)`

列表条数。

#### `int music_mw_get_track(int index, char* out, size_t cap)`

把下标对应的路径拷到 `out`（最多 `cap - 1` 个字符，结尾补 `\0`）。下标越界、`out` 为 `NULL` 或 `cap` 为 0，返回 `HAL_MUSIC_EINVAL`。

### 4.3 传输控制

所有函数返回 `0` 成功，负数失败；模块未初始化时返回 `HAL_MUSIC_ESTATE`。

| 函数 | 说明 |
|---|---|
| `int music_mw_play(int index)` | 播放指定下标。`index < 0` 表示续播当前曲目，没有当前曲目则从 0 开始。下标越界返回 `HAL_MUSIC_EINVAL`。返回 `0` 后，`MUSIC_EV_TRACK` 异步送达 |
| `int music_mw_pause(void)` | 暂停，只在播放中可用，否则 `HAL_MUSIC_ESTATE` |
| `int music_mw_resume(void)` | 恢复，只在暂停时可用，否则 `HAL_MUSIC_ESTATE` |
| `int music_mw_stop(void)` | 停止，不产生事件 |
| `int music_mw_next(void)` | 用户下一首，见下 |
| `int music_mw_prev(void)` | 用户上一首，见下 |
| `int music_mw_seek(int position_ms)` | 跳转，毫秒 |

**`music_mw_next()`**（用户操作）：

- 随机模式：从随机池取一首。
- 其他模式：当前下标加 1；到末尾则回到 0。所以用户按"下一首"在顺序模式和单曲循环下也会前进。
- 没有当前曲目则播放第 0 首；列表为空返回 `HAL_MUSIC_ESTATE`。

**`music_mw_prev()`**（用户操作）：

- 当前位置超过 2000 ms：**从头重播当前曲目**，不发 `MUSIC_EV_TRACK`。
- 否则随机模式从随机池取一首（不是历史上一首）；其他模式取上一首，在第 0 首时回到最后一首。
- 列表为空返回 `HAL_MUSIC_ESTATE`。

**自动切歌**（一首自然播完时）：

| 模式 | 行为 |
|---|---|
| `SEQUENTIAL` | 播下一首；最后一首播完发 `MUSIC_EV_LIST_END`，不再继续 |
| `REPEAT_ALL` | 播下一首；最后一首后回到第 0 首 |
| `REPEAT_ONE` | 重播同一首，每次重播都发 `MUSIC_EV_TRACK` |
| `SHUFFLE` | 从随机池取一首 |

**随机池**：包含尚未播过且不是当前曲目的所有下标；取空后重新填满。所以一个周期内每首只出现一次，相邻两首不会相同（列表只有一首时除外）。切换播放模式或替换播放列表会重置随机池。

### 4.4 播放模式

| 函数 | 说明 |
|---|---|
| `void music_mw_set_mode(music_mode_t mode)` | 设置模式，取值非法时忽略；会重置随机池 |
| `music_mode_t music_mw_get_mode(void)` | 当前模式，默认 `SEQUENTIAL` |

### 4.5 查询

| 函数 | 返回 |
|---|---|
| `hal_music_state_t music_mw_state(void)` | 播放状态 |
| `int music_mw_current_index(void)` | 当前下标，没有为 `-1` |
| `int music_mw_position_ms(void)` | 当前位置，毫秒 |
| `int music_mw_duration_ms(void)` | 总时长，未知为 `-1` |
| `hal_music_backend_t music_mw_backend(void)` | 当前后端 |

### 4.6 扫描转发

| 函数 | 说明 |
|---|---|
| `void music_mw_set_scan_ops(const music_scan_ops_t* ops)` | 注册扫描钩子，传 `NULL` 清除 |
| `int music_mw_scan_start(const char* mount_point)` | 调用 `ops->start`；没有注册返回 `HAL_MUSIC_ENOTSUP` |
| `int music_mw_scan_cancel(void)` | 调用 `ops->cancel`；没有注册返回 `HAL_MUSIC_ENOTSUP` |

扫描进度和结果不会通过 `MUSIC_EV_SCAN` 送达（保留）。典型做法是扫描提供方自己通知应用，应用再调用 `music_mw_set_playlist`。

---

## 5. 出错与回退

硬解后端出错（`HAL_MUSIC_EV_ERROR`）时：

1. 如果编译时 `MW_MUSIC_RETRY_SW=1`，当前后端是硬解，且这首歌还没有重试过：用软解重新播放同一首，成功则不发任何事件。
2. 否则发 `MUSIC_EV_ERROR`，`arg` 为错误码。**模块不会自动跳到下一首**，由应用决定（例如提示用户，或调用 `music_mw_next()`）。

当前交付的库只编入软解，所以所有错误都会直接以 `MUSIC_EV_ERROR` 上报。

---

## 6. 使用示例

```c
#include "music_mw.h"
#include <stdio.h>
#include <string.h>

static void on_music(music_event_t ev, int32_t arg, const music_info_t* info, void* user)
{
    (void)user;
    switch (ev) {
    case MUSIC_EV_TRACK:    printf("track %d\n", arg); break;
    case MUSIC_EV_POSITION: printf("pos %d/%d\n", arg, info->duration_ms); break;
    case MUSIC_EV_LIST_END: printf("end\n"); break;
    case MUSIC_EV_ERROR:    printf("error %d\n", arg); break;
    case MUSIC_EV_MEDIA:    printf("media %s %s\n", arg ? "in" : "out", info->mount); break;
    default: break;
    }
}

int start_playing(void)
{
    static music_track_t list[2];

    list[0].uid = 1;
    strncpy(list[0].path, "/media/usb0/a.mp3", sizeof(list[0].path) - 1);
    list[1].uid = 2;
    strncpy(list[1].path, "/media/usb0/b.flac", sizeof(list[1].path) - 1);

    music_mw_set_callback(on_music, NULL);
    music_mw_set_mode(MUSIC_MODE_REPEAT_ALL);
    if (music_mw_set_playlist(list, 2) != 2) return -1;
    return music_mw_play(0);
}
```
