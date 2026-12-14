#ifndef HCN_SETTINGS_MODEL_H
#define HCN_SETTINGS_MODEL_H

#include <stdbool.h>

/** 快照有效位和变化位共用；失败字段不以默认值冒充有效状态。 */
enum {
    SETTINGS_MODEL_LANGUAGE = 1u << 0,
    SETTINGS_MODEL_UNIT = 1u << 1,
    SETTINGS_MODEL_THEME = 1u << 2,
    SETTINGS_MODEL_VOLUME = 1u << 3,
    SETTINGS_MODEL_BRIGHTNESS = 1u << 4,
    SETTINGS_MODEL_AUTOMATIC = 1u << 5,
    SETTINGS_MODEL_VERSION = 1u << 6,
    SETTINGS_MODEL_NAVIGATION_VOLUME = 1u << 7,
    SETTINGS_MODEL_CALL_VOLUME = 1u << 8,
    SETTINGS_MODEL_RING_VOLUME = 1u << 9,
    SETTINGS_MODEL_ALL = (1u << 10) - 1
};

/** 共享只读快照；模块静态持有，消费线程内有效，字符串随下一次首次读取更新。
 *  language/unit 为 0 或 1，theme 为白天 0/黑夜 1/自动 2；音量及亮度单位为百分比。
 *  automatic 表示自动背光；valid 指示成功读取的字段。version 是固件版本字符串。 */
typedef struct {
    int language;
    int unit;
    int theme;
    int volume;             /**< 媒体实际输出音量，0..100。 */
    int navigation_volume;  /**< 导航记忆音量，0..100。 */
    int call_volume;        /**< 电话记忆音量，0..100。 */
    int ring_volume;        /**< 铃声记忆音量，0..100。 */
    int brightness;
    bool automatic;
    char version[128];
    unsigned valid;
} settings_model_t;

/** 消费线程通知变化及有效性变化，context 为借用指针；允许在回调中注销。
 *  不可重入事件派发；注册不补发通知，成功订阅后立即 get 获得首次读取快照。 */
typedef void (*settings_model_changed_cb_t)(unsigned changes, void *context);

/** 消费线程注册共享来源，最多 8 项；首个订阅先注册来源再首次读取。
 *  out 必须非空，成功返回 0 和非零句柄；失败返回负错误码且不改 out。
 *  来源注册失败全部回滚；字段读取失败以 valid 呈现，不阻止其余有效字段。 */
int settings_model_subscribe(settings_model_changed_cb_t callback, void *context, unsigned *out);
/** 消费线程注销，最后一个订阅释放来源；成功 0，非法或不存在返回负 errno。 */
int settings_model_unsubscribe(unsigned subscription);
/** 消费线程借用快照，调用者不得修改或释放；订阅存活期间随真实来源事件更新。 */
const settings_model_t *settings_model_get(void);

#endif
