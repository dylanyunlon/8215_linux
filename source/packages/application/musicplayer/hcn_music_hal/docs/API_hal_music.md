# libhcn_music_hal.so 接口说明

头文件：`hal_music.h`（在 middleware 的 `hal/include/`，随 `lib_mw` 安装到 `staging/usr/include/mw/`）
库文件：`libhcn_music_hal.so`（板上位置 `/usr/lib/`）
ABI 版本：`HAL_MUSIC_ABI_VERSION = 1`

这是一个纯 C 接口。调用方只需要 `hal_music.h`，不需要包含任何第三方头文件。

---

## 1. 最小示例

```c
#include "hal_music.h"
#include <stdio.h>
#include <unistd.h>

static volatile int g_done;

static void on_event(hal_music_event_t ev, int32_t arg, void* user)
{
    (void)user;
    if (ev == HAL_MUSIC_EV_FINISHED) g_done = 1;
    if (ev == HAL_MUSIC_EV_ERROR) { printf("error %d\n", arg); g_done = 1; }
}

int main(void)
{
    hal_music_cfg_t cfg = {0};
    int err = 0;
    hal_music_t* h;

    if (!hal_music_abi_check(HAL_MUSIC_ABI_VERSION)) return 1;

    cfg.size = sizeof(cfg);
    cfg.backend = HAL_MUSIC_BACKEND_AUTO;
    cfg.cb = on_event;

    h = hal_music_open(&cfg, &err);
    if (!h) return 2;

    if (hal_music_play(h, "/media/usb0/a.mp3", 0) == HAL_MUSIC_OK) {
        while (!g_done) usleep(100000);
    }
    hal_music_close(h);
    return 0;
}
```

编译：

```sh
arm-buildroot-linux-musleabihf-gcc -std=gnu11 -I<staging>/usr/include/mw -o demo demo.c -lhcn_music_hal
```

---

## 2. 返回码

所有返回 `int` 的函数：`0` 成功，负数失败。

| 宏 | 值 | 含义 |
|---|---|---|
| `HAL_MUSIC_OK` | 0 | 成功 |
| `HAL_MUSIC_EINVAL` | -1 | 参数错误，句柄为空，路径为空，`position_ms` 为负 |
| `HAL_MUSIC_ENOTSUP` | -2 | 后端未编入，或该后端在本机不可用 |
| `HAL_MUSIC_EOPEN` | -3 | 文件打不开 |
| `HAL_MUSIC_EDECODE` | -4 | 解码失败，或音频设备停滞（见 5.3） |
| `HAL_MUSIC_EDEVICE` | -5 | 音频设备不可用 |
| `HAL_MUSIC_ESTATE` | -6 | 当前状态不允许该操作 |

`hal_music_open` 的失败原因通过出参 `*err` 返回，同样使用这组值。

---

## 3. 类型

### 3.1 `hal_music_backend_t`

| 值 | 含义 |
|---|---|
| `HAL_MUSIC_BACKEND_HW` (0) | 厂商硬解 |
| `HAL_MUSIC_BACKEND_SW` (1) | 软解（FFmpeg 解码，ALSA 输出） |
| `HAL_MUSIC_BACKEND_AUTO` (2) | 仅用于 `open` 和 `play_on` 的参数：先 HW，失败转 SW |
| `HAL_MUSIC_BACKEND_NONE` (3) | 仅作为 `hal_music_backend()` 的返回值，表示没有活动后端 |

### 3.2 `hal_music_state_t`

| 值 | 含义 |
|---|---|
| `HAL_MUSIC_ST_IDLE` (0) | 尚未播放，或上一次以错误结束 |
| `HAL_MUSIC_ST_PLAYING` (1) | 播放中 |
| `HAL_MUSIC_ST_PAUSED` (2) | 已暂停 |
| `HAL_MUSIC_ST_STOPPED` (3) | 已停止，或自然播完 |

### 3.3 `hal_music_event_t`

| 值 | `arg` | 含义 |
|---|---|---|
| `HAL_MUSIC_EV_STATE` (0) | `hal_music_state_t` | 状态变化 |
| `HAL_MUSIC_EV_FINISHED` (1) | 0 | 一首自然播完 |
| `HAL_MUSIC_EV_ERROR` (2) | 负的返回码 | 播放出错，该曲目已终止 |
| `HAL_MUSIC_EV_POSITION` (3) | 位置，毫秒 | 播放位置，约每 250 ms 一次 |

### 3.4 回调类型

```c
typedef void (*hal_music_event_cb_t)(hal_music_event_t ev, int32_t arg, void* user);
```

### 3.5 `hal_music_cfg_t`

```c
typedef struct {
    uint32_t             size;
    hal_music_backend_t  backend;
    const char*          audio_dev;
    hal_music_event_cb_t cb;
    void*                cb_user;
} hal_music_cfg_t;
```

| 字段 | 说明 |
|---|---|
| `size` | **必填**，等于 `sizeof(hal_music_cfg_t)`。库只读取 `size` 以内的字段 |
| `backend` | `HW`、`SW` 或 `AUTO` |
| `audio_dev` | 预留，当前版本忽略。输出设备固定为 `plughw:0,0` |
| `cb` | 事件回调，可为 `NULL` |
| `cb_user` | 原样传回回调的第三个参数 |

`hal_music_t` 是不透明句柄。

---

## 4. 函数

### 4.1 生命周期

#### `int hal_music_abi_check(int header_version)`

比较调用方头文件的 `HAL_MUSIC_ABI_VERSION` 与库的版本。一致返回 `1`，不一致返回 `0`。**启动时先调用一次**，返回 `0` 就不要继续使用。

#### `hal_music_t* hal_music_open(const hal_music_cfg_t* cfg, int* err)`

打开播放器。成功返回句柄，失败返回 `NULL`，原因写入 `*err`（`err` 可传 `NULL`）。

| `cfg->backend` | 行为 |
|---|---|
| `HW` | 只打开硬解后端。失败（未编入、本机不支持）则整体失败 |
| `SW` | 只打开软解后端 |
| `AUTO` | 尝试打开硬解（失败被忽略），软解必须成功 |

- `cfg` 为 `NULL`，或 `cfg->size` 小于 `sizeof(uint32_t) + sizeof(hal_music_backend_t)`（即连 `backend` 字段都没覆盖到），返回 `HAL_MUSIC_EINVAL`。
- 只有 `cfg->size` 覆盖到 `cb_user` 之后，`cb` 与 `cb_user` 才会被读取。
- 成功后库内部会起一个位置通知线程。
- 刚打开时活动后端是软解（如果已打开），否则是硬解。

#### `void hal_music_close(hal_music_t* h)`

停止播放，等待所有内部线程退出，然后释放句柄。`h` 为 `NULL` 安全。返回后不会再有任何回调。

**不得在事件回调里调用。**

### 4.2 传输控制

这些函数彼此串行（内部有互斥），可以从任意线程调用，但**不得在事件回调里调用**，原因见第 5 节。

#### `int hal_music_play(hal_music_t* h, const char* path, int32_t start_ms)`

等价于 `hal_music_play_on(h, HAL_MUSIC_BACKEND_AUTO, path, start_ms)`。

#### `int hal_music_play_on(hal_music_t* h, hal_music_backend_t backend, const char* path, int32_t start_ms)`

开始播放一个文件。

| 参数 | 说明 |
|---|---|
| `backend` | `HW`、`SW` 或 `AUTO`；指定的后端没有打开则返回 `HAL_MUSIC_ENOTSUP` |
| `path` | UTF-8 路径，不能为 `NULL` 或空串。函数返回后即可释放，库内部已拷贝 |
| `start_ms` | 起播位置，毫秒；`0` 表示从头。软解下起播后再发起一次跳转，尽力而为 |

行为：

- 正在播放时，先停止当前曲目再开始新的。
- `AUTO` 按 HW、SW 的顺序尝试：每个后端先停掉另一个，再调用自己的播放；失败则换下一个。最终返回最后一次的结果。
- 返回表示**播放已启动**，不表示文件有效。软解下文件打不开、格式不支持，通常在稍后以 `HAL_MUSIC_EV_ERROR` 报告，此时 `play` 本身返回 `HAL_MUSIC_OK`。
- 会等待上一个播放线程退出，通常很快，但不是严格非阻塞。

#### `int hal_music_pause(hal_music_t* h)`

暂停。只有 `HAL_MUSIC_ST_PLAYING` 时可用，否则返回 `HAL_MUSIC_ESTATE`。成功时触发 `EV_STATE(PAUSED)`。

#### `int hal_music_resume(hal_music_t* h)`

恢复。只有 `HAL_MUSIC_ST_PAUSED` 时可用，否则返回 `HAL_MUSIC_ESTATE`。成功时触发 `EV_STATE(PLAYING)`。

#### `int hal_music_stop(hal_music_t* h)`

停止当前播放，可重复调用。**主动停止不产生任何事件**（既没有 `STOPPED` 状态事件，也没有 `FINISHED`），调用后 `hal_music_state()` 返回 `HAL_MUSIC_ST_STOPPED`。没有活动后端时返回 `HAL_MUSIC_OK`。

#### `int hal_music_seek(hal_music_t* h, int32_t position_ms)`

跳转到指定位置（毫秒）。`position_ms` 为负返回 `HAL_MUSIC_EINVAL`。请求被异步执行，同时只保留一个请求，后一个会覆盖前一个。

### 4.3 查询

查询函数不加锁，可以从任意线程调用，**包括事件回调**。

| 函数 | 返回 |
|---|---|
| `hal_music_state_t hal_music_state(const hal_music_t* h)` | 当前状态。`h` 为 `NULL` 返回 `IDLE` |
| `int32_t hal_music_position_ms(const hal_music_t* h)` | 当前位置，毫秒。停止后不保证归零 |
| `int32_t hal_music_duration_ms(const hal_music_t* h)` | 总时长，毫秒；未知返回 `-1`（解码器刚打开前，或流没有时长信息） |
| `hal_music_backend_t hal_music_backend(const hal_music_t* h)` | 当前活动后端；没有返回 `NONE` |
| `const char* hal_music_backend_name(const hal_music_t* h)` | `"hw"`、`"sw"` 或 `"none"`，指向常量字符串 |
| `uint32_t hal_music_backends_built(void)` | 本库编入了哪些后端：位 0 为硬解，位 1 为软解 |

`hal_music_backends_built()` 反映的是**库的编译配置**，不是调用方包含的头文件里 `HAL_MUSIC_HW` 的值。当前交付的库只编入软解，返回 `2`。

---

## 5. 事件与线程

### 5.1 触发线程

回调可能在三种线程里被调用，所以**回调必须是线程安全的**：

| 事件 | 触发线程 |
|---|---|
| `EV_STATE(PLAYING)`（开始解码时） | 播放线程 |
| `EV_STATE(PLAYING)`（`resume` 引起） | 调用 `hal_music_resume` 的线程，同步触发 |
| `EV_STATE(PAUSED)` | 调用 `hal_music_pause` 的线程，同步触发 |
| `EV_STATE(STOPPED)` + `EV_FINISHED` | 播放线程，自然播完时依次触发 |
| `EV_ERROR` | 播放线程 |
| `EV_POSITION` | 库内部的位置线程，只在 `PLAYING` 时每 250 ms 触发 |

### 5.2 回调里的限制

- **允许：** 查询函数；拷贝数据；向自己的队列投递消息。
- **禁止：** `hal_music_play`、`play_on`、`pause`、`resume`、`stop`、`seek`、`close`。

原因：`pause` 和 `resume` 的事件是在持有库内部互斥锁时同步触发的，回调里再调用这些函数会死锁；自然播完的回调运行在播放线程里，此时调用 `play` 会等待自己退出。

回调必须秒返。推荐做法是只把事件投到自己的队列，由另一个线程处理（`music_mw` 就是这样做的）。

### 5.3 各事件的细节

- **`EV_FINISHED`**：只在自然播完时触发。主动 `stop`、出错、被新的 `play` 打断都不会触发。
- **`EV_ERROR`**：`arg` 是负的返回码，当前软解后端上报 `HAL_MUSIC_EDECODE`。触发后播放线程已退出，之后不会再有 `FINISHED`，`hal_music_state()` 返回 `HAL_MUSIC_ST_IDLE`。出现的场景：
  - 文件无法打开或解码；
  - 音频设备打不开，或设备停滞（超过 3 秒没有消耗数据）。
- **`EV_POSITION`**：暂停时不触发。
- 来自非活动后端的事件会被丢弃。

### 5.4 一首歌的典型事件序列

```
play()  ->  STATE(PLAYING)  ->  POSITION ... POSITION  ->  STATE(STOPPED)  ->  FINISHED
```

中途 `pause` / `resume`：

```
STATE(PAUSED)   （在 pause 调用线程）
STATE(PLAYING)  （在 resume 调用线程）
```

出错：

```
STATE(PLAYING) -> ERROR(-4)        （之后没有 FINISHED）
```

---

## 6. 后端与回退

- **HW 后端**：当前交付的库未编入（编译时 `HAL_MUSIC_HW=0`）。DA 版厂商接口的 `play()` 不带文件路径，后端在检测到这一点时会让 `open` 返回 `HAL_MUSIC_ENOTSUP`。
- **SW 后端**：FFmpeg 解码，输出 float，交给 ALSA 的 `plughw:0,0` 转换；设备不接受 float 时回落到 S16_LE。
- **`AUTO`**：由库内部逐曲回退（同步失败时）。**异步出错**（`EV_ERROR`）不会自动重试，由上层决定（`music_mw` 在硬解出错时用软解重试一次）。

---

## 7. 兼容性约定

- 库只导出 `hal_music_*` 共 15 个符号，其余符号全部隐藏，构建时会校验。
- 新增函数不会改变已有函数的行为；结构体只在末尾追加字段，调用方必须填写 `size`。
- 出现不兼容变更时才会提升 `HAL_MUSIC_ABI_VERSION`，`hal_music_abi_check` 用来发现这种情况。

## 8. 已知限制

- 没有音量、静音、均衡器接口。
- 没有标签、封面、歌词读取接口（扫描和标签在 `libmusicplayer` 里）。
- 没有预加载下一首、无缝播放的接口。
- 输出设备固定，`audio_dev` 暂不生效。
- 一个进程里同时打开多个句柄未经测试，建议只开一个。
