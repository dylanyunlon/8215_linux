#ifndef HCN_BT_MUSIC_VIEWMODEL_H
#define HCN_BT_MUSIC_VIEWMODEL_H
#include "../model/media_model.h"
/** 蓝牙页面显示缓存，文本自有；仅 UI 线程访问，生命周期至进程结束。 */
typedef struct {
    bool connected, playing;
    unsigned cover_revision; /**< 封面版本；仅随共享媒体模型事件更新。 */
    char title[96], artist[96], album[96], position[16], duration[16];
    int position_seconds, duration_seconds;
    int volume;
    bool volume_valid;
    char volume_text[16];
} bt_music_viewmodel_t;
typedef void (*bt_music_viewmodel_changed_cb_t)(void *context);
/** 注册页面通知，不立即回调；0 成功，负 errno 失败，重复打开为 -EBUSY。 */
int bt_music_viewmodel_open(bt_music_viewmodel_changed_cb_t cb, void *context);
/** 释放页面订阅，可重复调用。 */
void bt_music_viewmodel_close(void);
/** 借用只读 VM 缓存，不可释放。 */
const bt_music_viewmodel_t *bt_music_viewmodel_get(void);
/** UI 线程提交播放、切源、切曲或音量命令；0 接收，负 errno 失败。 */
int bt_music_viewmodel_command(const char *command, int value);
/** 更新音量缓存，不创建定时器。 */
void bt_music_viewmodel_refresh_volume(void);
#endif
