#ifndef RADIO_MODEL_H
#define RADIO_MODEL_H

#include <media/vs_media.h>

#define RADIO_MODEL_PRESETS 18
#define RADIO_MODEL_CHANGED_RADIO VS_MEDIA_CHANGED_RADIO
#define RADIO_MODEL_CHANGED_SOURCE VS_MEDIA_CHANGED_SOURCE

/** 回调在媒体消费线程执行；changes 为上述变化位，context 借用至退订返回。 */
typedef void (*radio_model_changed_cb_t)(unsigned changes, void *context);

/** 共享只读收音快照，静态生命周期；仅在同一消费线程访问，禁止调用方修改。 */
typedef struct {
    vs_radio_range_t range; /**< VS 提供的当前范围，range_valid=false 时不可调谐。 */
    bool range_valid;
    vs_radio_info_t info; /**< 实际服务快照，频率单位 kHz。 */
    int presets[RADIO_MODEL_PRESETS]; /**< 零起始预置，0 表示空槽。 */
    int count; /**< 有效数组长度 0..18；读取失败保留同频段旧值。 */
} radio_model_t;

/** 取得借用的静态快照；不读服务，首次成功订阅后初值有效，退订后保留末值。 */
const radio_model_t *radio_model_get(void);
/** 共享最多 8 个订阅；cb/out 非空，ctx 可空；成功 0，失败负 errno，失败置 *out=0。
 * 首个订阅先接服务通知再同步读取初值；注册不回调。所有操作在消费线程串行执行。
 * 句柄由调用方持有，回调内允许退订/重订，不允许重入媒体事件派发。 */
int radio_model_subscribe(radio_model_changed_cb_t cb, void *ctx, unsigned *out);
/** 退订句柄，成功 0，无效句柄负 errno；最后退订释放服务订阅，保留后台播放。 */
int radio_model_unsubscribe(unsigned subscription);
/** 仅初值、事件或用户命令后显式回读，禁止定时调用。
 * changes 为通知位，0 表示不通知；返回预置读取数量或负 errno，回调仅消费最新状态。 */
int radio_model_read(unsigned changes);

#endif
