#ifndef HCN_SETTINGS_VIEWMODEL_H
#define HCN_SETTINGS_VIEWMODEL_H

#include "../model/settings_model.h"
#include <audio/vs_audio.h>

/** 页面 VM，调用方零初始化并在消费线程持有，销毁 View 前先 stop。
 *  snapshot 是页面拥有的值快照，无 LVGL/硬件对象；changed/context 借用至 stop。 */
typedef struct {
    settings_model_t snapshot;
    unsigned subscription;
    void (*changed)(unsigned changes, void *context);
    void *context;
} settings_viewmodel_t;

/** 消费线程注册并首次读取；vm/callback 非空，context 可空。
 *  成功 0，不主动回调，调用者随后首次渲染；失败负错误码，重复启动 -EALREADY。 */
int settings_viewmodel_start(settings_viewmodel_t *vm,
                             void (*callback)(unsigned changes, void *context), void *context);
/** 消费线程停止订阅，NULL 无操作；返回后不再访问 View 上下文。 */
void settings_viewmodel_stop(settings_viewmodel_t *vm);
/** 语言 0 中文/1 英文；仅保存真实值，成功 0，失败服务结果或负 errno。 */
int settings_viewmodel_set_language(settings_viewmodel_t *vm, int language);
/** 主题 0 白天/1 黑夜/2 自动；不调用 LVGL，成功 0，失败服务结果或负 errno。 */
int settings_viewmodel_set_theme(settings_viewmodel_t *vm, int theme);
/** 记忆独立类别的音量百分比 0..100；媒体同时应用输出，其余类别保留值。
 *  vm 必须已启动；返回 VS 音频接口结果或负 errno。 */
int settings_viewmodel_set_category_volume(settings_viewmodel_t *vm,
                                         vs_audio_volume_type_t type, int percent);
/** 设置媒体音量百分比 0..100；不伪造独立通话/导航音量，返回底层结果或负 errno。 */
int settings_viewmodel_set_volume(settings_viewmodel_t *vm, int percent);
/** 设置手动背光百分比 0..100，返回底层结果或负 errno。 */
int settings_viewmodel_set_brightness(settings_viewmodel_t *vm, int percent);
/** 基于有效快照切换自动背光；未知状态 -ENODATA，否则返回底层结果或负 errno。 */
int settings_viewmodel_toggle_automatic(settings_viewmodel_t *vm);

#endif
