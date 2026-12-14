#ifndef VS_SETTINGS_H
#define VS_SETTINGS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 运行状态变化位；亮度包含百分比和自动模式，不代表持久化值。 */
enum {
    VS_SETTINGS_RUNTIME_VOLUME = 1u << 0,
    VS_SETTINGS_RUNTIME_BRIGHTNESS = 1u << 1
};
/** 消费线程回调，changes 为变化位集，context 为借用指针。 */
typedef void (*vs_settings_runtime_cb_t)(unsigned changes, void *context);
/** 消费线程注册，最多 8 项；成功 0 并输出非零句柄，失败返回 settings 错误码。
 *  out 非空且失败不修改；不补发初值，注册后须首次读取状态。 */
int vs_settings_runtime_subscribe(vs_settings_runtime_cb_t callback, void *context, unsigned *out);
/** 消费线程注销，成功后不再访问 context；失败返回 settings 错误码。 */
int vs_settings_runtime_unsubscribe(unsigned subscription);
/** 来源线程在音量写入成功或背光实际变化后提交位集，合并后在消费线程通知。
 *  不读硬件、不操作 UI；服务初始化后调用，禁止硬件中断上下文。 */
void vs_settings_runtime_notify(unsigned changes);

/** 持久化设置键；与中间件参数编号无关，值统一使用 int32_t 传递。 */
typedef enum {
    VS_SETTING_LANGUAGE = 0, /**< 0 中文、1 英文。 */
    VS_SETTING_UNIT,         /**< 0 公制、1 英制。 */
    VS_SETTING_BRIGHTNESS,   /**< 0 自动、1..5 手动档位；不是亮度百分比。 */
    VS_SETTING_THEME,        /**< 0 白天、1 黑夜、2 自动。 */
    VS_SETTING_BLUETOOTH,    /**< 0 关闭、1 开启。 */
    VS_SETTING_MEDIA_VOLUME,      /**< 媒体音量百分比，0..100，默认 50。 */
    VS_SETTING_NAVIGATION_VOLUME, /**< 导航音量百分比，0..100，默认 50。 */
    VS_SETTING_CALL_VOLUME,       /**< 电话音量百分比，0..100，默认 50。 */
    VS_SETTING_RING_VOLUME,       /**< 铃声音量百分比，0..100，默认 50。 */
    VS_SETTING_COUNT
} vs_setting_e;

/** 设置操作结果；区别参数非法、尚未恢复与底层读写失败。 */
typedef enum {
    VS_SETTING_OK = 0,
    VS_SETTING_ERR_ARGUMENT = -1,
    VS_SETTING_ERR_NOT_READY = -2,
    VS_SETTING_ERR_BACKEND = -3,
    VS_SETTING_ERR_CAPACITY = -4,
    VS_SETTING_ERR_NOT_FOUND = -5,
    VS_SETTING_ERR_BUSY = -6
} vs_setting_result_e;

/** 读取持久化值；out 非空，失败不修改输出。
 *  返回 OK/ARGUMENT/NOT_READY/BACKEND；不把默认值伪装成已恢复值。
 *  底层参数服务负责同步与落盘；接口不能在硬件中断上下文调用。 */
int vs_setting_read(vs_setting_e key, int32_t *out);

/** 校验键与值范围后保存；返回值同 read。
 *  成功表示底层接受保存，落盘时机沿用参数服务；不额外触发主题、蓝牙等业务动作。 */
int vs_setting_write(vs_setting_e key, int32_t value);

/** 设置变更订阅句柄；0 无效，生命周期内不复用。 */
typedef uint32_t vs_setting_subscription_t;

/** 回调由 vs_setting_dispatch 在消费线程调用；context 为借用指针。
 *  同键多次成功写入合并为最新值；不补发注册前的变更，可在回调中注销订阅。
 *  禁止回调重入 dispatch 或销毁服务。 */
typedef void (*vs_setting_cb_t)(vs_setting_e key, int32_t value, void *context);

/** 订阅一个键，COUNT 表示全部键；最多 8 项，失败不改 out。
 *  注册/注销/派发由同一消费线程串行调用；返回 OK/ARGUMENT/CAPACITY。 */
int vs_setting_subscribe(vs_setting_e key, vs_setting_cb_t callback, void *context,
                         vs_setting_subscription_t *out);
/** 注销句柄；返回 OK/ARGUMENT/NOT_FOUND，之后不再访问该 context。 */
int vs_setting_unsubscribe(vs_setting_subscription_t subscription);
/** 派发成功写入的最新值，不读取后端；返回回调数或 ERR_BUSY。 */
int vs_setting_dispatch(void);

#ifdef __cplusplus
}
#endif
#endif
