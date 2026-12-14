#ifndef HCN_MUSIC_VIEWMODEL_H
#define HCN_MUSIC_VIEWMODEL_H
#include "../model/media_model.h"
/** 页面显示缓存，字符串自有；仅 UI 线程使用，生命周期至进程结束。 */
typedef struct {
    char title[256], artist[256], path[512];
    char position[32], duration[32], preview[32];
    char lyrics[5][256];
    vs_music_track_t tracks[6]; /**< 可见窗口；选曲携带同次查询 revision。 */
    int track_count, offset, count, selected;
    uint32_t revision;
    int position_ms, duration_ms, mode;
    bool playing, scanning, error, has_lyrics;
    int volume;
    bool volume_valid;
    char volume_text[16];
} music_viewmodel_t;
typedef void (*music_viewmodel_changed_cb_t)(void *context);
/** 注册页面通知，不立即回调；0 成功，负 errno 失败，重复打开为 -EBUSY。 */
int music_viewmodel_open(music_viewmodel_changed_cb_t cb, void *context);
/** 释放订阅，可重复调用。 */
void music_viewmodel_close(void);
/** 借用只读 VM 缓存，不可释放。 */
const music_viewmodel_t *music_viewmodel_get(void);
/** 设置列表零基偏移；失效窗口清空，防止目录换代后误选。 */
void music_viewmodel_set_offset(int offset);
/** 毫秒位置格式化到 VM 缓存，不提交 seek；返回借用字符串。 */
const char *music_viewmodel_preview(int position_ms);
/** UI 线程提交命令；value 为毫秒、音量或零基窗口槽位；0 接收，负 errno 失败。 */
int music_viewmodel_command(const char *command, int value);
/** 更新音量缓存，供设置事件/重绘使用，不创建定时器。 */
void music_viewmodel_refresh_volume(void);
#endif
