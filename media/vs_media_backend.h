#ifndef VS_MEDIA_BACKEND_H
#define VS_MEDIA_BACKEND_H

#include "vs_media.h"
#include "vs_media_art.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * 平台装配契约，供 composition root 连接现有 SDK adapter，不供 UI 使用。
 * 表按值复制，函数指针在注销前一直有效；装配、控制、轮询和销毁在同一线程串行。
 * 后端自行把 SDK 工作线程状态交接为副本，不能在 SDK 线程调用服务订阅者。
 */
typedef struct {
    void (*deinit)(void);
    void (*poll)(void);
    int (*select)(bool selected);
    int (*play)(void);
    int (*play_pause)(void);
    int (*next)(void);
    int (*previous)(void);
    int (*seek)(int position_ms);
    int (*rescan)(void);
    int (*set_mode)(vs_music_mode_t mode);
    int (*get_lyrics)(const char *path, int position_ms, vs_music_lyric_line_t lines[5]);
    int (*query_tracks)(vs_music_scope_t scope, const char *key, int first,
                        vs_music_track_t *tracks, int capacity, uint32_t *revision);
    int (*get_groups)(vs_music_scope_t scope, int first, char (*keys)[512], int capacity,
                      uint32_t *revision);
    int (*play_query)(vs_music_scope_t scope, const char *key, int index, uint32_t revision);
    void (*get_snapshot)(vs_music_snapshot_t *snapshot);
} vs_music_backend_t;

/** 蓝牙媒体桥；select 负责焦点/输出联动，命令返回请求转交结果。 */
typedef struct {
    int (*select)(bool active);
    int (*play)(void);
    int (*play_pause)(void);
    int (*previous)(void);
    int (*next)(void);
    void (*snapshot)(vs_bt_music_snapshot_t *snapshot);
    size_t (*cover_copy)(unsigned revision, unsigned char **data);
} vs_bt_music_backend_t;

/** 收音会话桥；具体调频/预置等接口仍使用 vs_radio，不向 UI 暴露 MW。 */
typedef struct {
    int (*select)(bool active);
    void (*snapshot)(vs_radio_info_t *snapshot);
} vs_radio_session_backend_t;

/** 异步封面缓存桥；acquire/release 之间保有像素有效性。 */
typedef struct {
    void (*request)(const char *path);
    int (*request_data)(const char *key, const uint8_t *data, size_t size);
    bool (*pending)(const char *path);
    vs_media_art_t *(*acquire)(const char *path);
    void (*release)(vs_media_art_t *art);
    vs_media_art_pixels_t (*cover)(const vs_media_art_t *art);
    vs_media_art_pixels_t (*background)(const vs_media_art_t *art);
    uint8_t (*background_tint)(const vs_media_art_t *art, bool day);
} vs_media_art_backend_t;

/**
 * 在页面创建前注册完整的可选后端，NULL 表示不提供该能力；所有非 NULL 表必须完整。
 * 返回 0 成功，非法表 -EINVAL，已有装配 -EBUSY。失败不改变现有服务。
 */
/** 来源线程提交快照变化提示；仅唤醒消费线程，不直接访问 UI。changes 使用 VS_MEDIA_CHANGED_*。 */
void vs_media_backend_notify(unsigned changes);

int vs_media_register_backends(const vs_music_backend_t *music,
                               const vs_bt_music_backend_t *bluetooth,
                               const vs_radio_session_backend_t *radio,
                               const vs_media_art_backend_t *art);

#ifdef __cplusplus
}
#endif
#endif
