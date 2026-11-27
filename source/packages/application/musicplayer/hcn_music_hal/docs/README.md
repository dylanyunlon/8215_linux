# hcn_music_hal

本地音乐播放的接口库与中间件模块。

```
应用 (hcn_application / UI)
    │   music_mw_*          lib_mw.a（静态），MW_MUSIC_ENABLE=1 时编入
    ▼
music_mw   播放列表 / 播放模式 / 自动切歌 / 硬解转软解重试 / U 盘与 SD 卡插拔
    │   hal_music_*         libhcn_music_hal.so（动态），纯 C 接口
    ▼
hal_music  软解后端：FFmpeg 解码 → ALSA(plughw:0,0)
           硬解后端：当前未编入
```

## 文档

| 文档 | 内容 | 读者 |
|---|---|---|
| `API_hal_music.md` | `libhcn_music_hal.so` 的全部函数、类型、返回码、事件与线程规则 | 直接调用 so 的开发者 |
| `API_music_mw.md` | `music_mw` 的全部函数、事件、播放模式与切歌规则 | 做播放器界面和业务逻辑的开发者 |
| `INTEGRATION.md` | 构建、链接、安装、支持的格式、测试程序、排错、许可 | 集成和测试人员 |

## 该用哪一层

- 只需要"播放一个文件，播完通知我"：直接用 `hal_music`。
- 需要播放列表、循环和随机、上一首下一首、U 盘插拔通知：用 `music_mw`。

## 三个必须知道的规则

1. **回调里不能调用控制函数。** `hal_music` 的事件回调在播放线程等内部线程里触发，回调里调用 `play`、`pause`、`stop` 等会死锁。只把事件投到自己的队列。
2. **主动停止不产生事件。** 只有自然播完才有 `FINISHED`，出错用 `ERROR`。
3. **`play` 返回 0 不代表文件有效。** 打不开或格式不支持会随后以 `ERROR` 报告。

## 第三方与许可

音频引擎是 BSD-3-Clause 的第三方代码，随库分发时需要提供 `awtk_app/src/hcn_audio/NOTICE`。详见 `INTEGRATION.md` 第 9 节。
