#ifndef VS_MEDIA_H
#define VS_MEDIA_H

#include "vs_music.h"
#include "../radio/vs_radio.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 逻辑媒体源；NONE 表示已停止本次会话输出，不代表硬件不存在。 */
typedef enum {
    VS_MEDIA_NONE,
    VS_MEDIA_LOCAL_MUSIC,
    VS_MEDIA_RADIO,
    VS_MEDIA_BLUETOOTH,
    VS_MEDIA_SOURCE_COUNT
} vs_media_source_t;

/** 蓝牙媒体快照副本，不包含配对、电话簿或通话等连接域信息。 */
typedef struct {
    bool connected;          /**< 媒体通道连接状态，不等同于电话连接。 */
    bool playing;            /**< SDK 报告的播放状态。 */
    char title[96];          /**< UTF-8 歌曲标题；未连接为空。 */
    char artist[96];         /**< UTF-8 歌手；未连接为空。 */
    char album[96];          /**< UTF-8 专辑；未连接为空。 */
    char position[16];       /**< SDK 的 mm:ss 时间文本；不支持 seek。 */
    char duration[16];       /**< SDK 的 mm:ss 时长文本。 */
    unsigned cover_revision; /**< 封面版本，变化时向封面服务请求新数据。 */
} vs_bt_music_snapshot_t;

/** 状态通知只表示最新状态变化；不用于不可丢失的业务事件。 */
enum {
    VS_MEDIA_CHANGED_SOURCE = 1u,
    VS_MEDIA_CHANGED_LOCAL = 2u,
    VS_MEDIA_CHANGED_BLUETOOTH = 4u,
    VS_MEDIA_CHANGED_RADIO = 8u,
    VS_MEDIA_CHANGED_ARTWORK = 16u
};
typedef unsigned vs_media_subscription_t;
typedef void (*vs_media_callback_t)(unsigned changes, void *context);

/**
 * 在消费/UI 线程串行调用所有媒体 API。先停止旧源再启用目标源并请求播放。
 * 返回 0 表示控制请求被接收，不保证已经发声；-EINVAL 为非法源，-ENODEV 为无后端。
 * 旧源停止失败保留原选择；目标启用失败将会话置 NONE，不自动恢复旧源。
 * 不更改 LVGL 页面、布局或任何控件状态。
 */
int vs_media_select(vs_media_source_t source);
/**
 * 在事件消费线程控制启动期媒体输出。pending 为 true 时保留最后一次切源或起播请求，
 * 选择 NONE 可取消。功放音量恢复后传 false 重放请求，返回后端结果；无待处理请求返回 0。
 */
int vs_media_set_audio_pending(bool pending);
/** 查询当前逻辑选择，未建立会话为 NONE；不是硬件焦点查询。 */
vs_media_source_t vs_media_selected(void);
/** 按注册后端查询编译/装配支持；不代表设备已连接或硬件就绪。 */
bool vs_media_supports(vs_media_source_t source);
/** 事件执行器在消费线程派发后端变化；保留显式调用用于测试，生产入口无需定时调用。 */
void vs_media_poll(void);
/**
 * 注册最多 8 个独立订阅；0 成功，非法参数/容量不足为负 errno。
 * handle 由调用方持有；回调在事件消费线程执行，可注销自身或其他订阅，不能重入 poll。
 * 注册时不立即回调；首次事件派发可报告与上次采样的差异，初值主动读取快照。
 * context 生命周期覆盖订阅期。
 */
int vs_media_subscribe(vs_media_callback_t callback, void *context,
                       vs_media_subscription_t *handle);
/** 注销当前句柄；重复/失效句柄返回 -ENOENT，0 为非法句柄。 */
int vs_media_unsubscribe(vs_media_subscription_t handle);
/** 清订阅、尝试停用当前源、销毁后端。UI 必须先释放所有封面引用；之后可重新装配。 */
void vs_media_deinit(void);
/** 获取蓝牙快照到调用方，NULL 无操作；未装配或断开时媒体字符串为空。 */
void vs_bt_music_get_snapshot(vs_bt_music_snapshot_t *snapshot);
/** 蓝牙播放、切曲请求；0 为已转交，未装配返回 -ENODEV，未连接返回 -ENOTCONN。 */
int vs_bt_music_play(void);
int vs_bt_music_play_pause(void);
int vs_bt_music_previous(void);
int vs_bt_music_next(void);

#ifdef __cplusplus
}
#endif
#endif
