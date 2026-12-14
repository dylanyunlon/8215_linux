/**
 * @file vs_audio.h
 * @brief 音源路由、系统音量及 PCM 策略公共契约。
 */

#ifndef VS_AUDIO_H
#define VS_AUDIO_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 音源身份用于路由选择，不等同于焦点 ID 或 PCM 用途。 */
typedef enum {
    VS_AUDIO_SOURCE_NONE = 0,
    VS_AUDIO_SOURCE_RADIO,
    VS_AUDIO_SOURCE_LOCAL_MUSIC,
    VS_AUDIO_SOURCE_BLUETOOTH_MUSIC
} vs_audio_source_t;

/** requested_source 是请求源，active_source 是实际已打开的路由。 */
typedef struct {
    vs_audio_source_t requested_source;
    vs_audio_source_t active_source;
    bool muted;
    bool has_focus;
    int last_error;
} vs_audio_status_t;

/** 初始化焦点管理器、音源状态和 PCM 策略；可重复调用，失败返回负错误码。 */
int vs_audio_init(void);

/** 停止当前路由并注销音频焦点、PCM 策略；应在媒体 adapter 停止后调用。 */
void vs_audio_deinit(void);

/** 选择受 VS 管理的音源；NONE 停止并释放焦点。保留数字源兼容入口，使用收音焦点身份。 */
int vs_audio_select_source(vs_audio_source_t source);

/** 供已获得焦点的数字源 adapter 开关输出；本接口不申请焦点，收音应使用 select_source。 */
int vs_audio_set_output_active(vs_audio_source_t source, bool active);

/** 设置活动源的静音并记录到该源；无活动源时记入收音静音状态。未初始化返回 -ENODEV。 */
int vs_audio_set_mute(bool muted);

/** 独立记忆的用户音量类别；不同于音源校准增益。 */
typedef enum {
    VS_AUDIO_VOLUME_MEDIA = 0,
    VS_AUDIO_VOLUME_NAVIGATION,
    VS_AUDIO_VOLUME_CALL,
    VS_AUDIO_VOLUME_RING,
    VS_AUDIO_VOLUME_COUNT
} vs_audio_volume_type_t;

/** 保存分类音量，0..100（0 有效）；媒体同时应用现有功放输出。
 * 其它类别仅持久化，独立导航/电话/铃声输出尚未接通，不写全局功放。
 * 调用方与音源控制串行调用；返回 0 成功、负数为参数/未恢复/后端失败。
 * 保存沿用参数服务防抖落盘，成功不代表已经写入闪存。 */
int vs_audio_set_category_volume(vs_audio_volume_type_t type, int volume);
/** 读取已记忆值，不读取硬件；失败不修改 out，输出指针不得为空。 */
int vs_audio_get_category_volume(vs_audio_volume_type_t type, int *out);

/** 设置并记忆系统媒体音量，范围 0..100；不改变各源的 ADEC 或 PCM 策略增益。 */
int vs_audio_set_volume(int volume);

/** 读取系统媒体音量到 volume；空指针返回 -EINVAL，HAL 错误原样返回。 */
int vs_audio_get_volume(int *volume);

/** 复制当前音源状态；NULL 无操作。与路由控制串行调用，不提供跨线程快照锁。 */
void vs_audio_get_status(vs_audio_status_t *status);

/** PCM 每流用途；UNKNOWN 保持原幅，收音和蓝牙音乐不经此衰减。 */
typedef enum {
    VS_AUDIO_PCM_LOCAL_MUSIC = 0,
    VS_AUDIO_PCM_LOCAL_RING,
    VS_AUDIO_PCM_INBAND_RING,
    VS_AUDIO_PCM_BT_CALL,
    VS_AUDIO_PCM_UNKNOWN
} vs_audio_pcm_usage_t;

/*
 * Gains default to unity (65536); UNKNOWN always passes unity.
 * HCN_PCM_LOCAL_GAIN_Q16 accepts decimal 0..65536 at init, unless explicitly set.
 * HCN_PCM_BT_LOCAL_RING_PROCESS,
 * HCN_PCM_BT_RING_PROCESS and HCN_PCM_BT_CALL_PROCESS select exact /proc/exe
 * basenames at init. Kernel-created speech streams use their explicit speech tag.
 * Missing or non-unique matches stay unbound; explicit bindings take precedence.
 * Unclassified new streams wait up to 60ms for adapter events, then pass unity.
 * bind_process(..., 0) disables an explicit producer binding; LOCAL_MUSIC is
 * always restricted to getpid(). Usage notifications do not mute streams.
 * Set gain separately. Existing roles persist, except bound speech inband/call.
 * APIs return zero or negative errno; init tolerates a missing kernel device.
 */
/** 启动内核 PCM 策略事件线程；幂等，缺少策略设备时允许无策略运行。 */
int vs_audio_pcm_policy_init(void);

/** 停止并等待工作线程，关闭策略设备并清除活动用途；保留已配置的增益和绑定。 */
void vs_audio_pcm_policy_deinit(void);

/** 通知某用途是否活动；只影响流归类，不等同于静音。非法用途返回 -EINVAL。 */
int vs_audio_pcm_set_usage(vs_audio_pcm_usage_t usage, bool active);

/** 设置用途的 Q16 衰减，0=静音、65536=原幅；工作线程更新已匹配的流。 */
int vs_audio_pcm_set_gain(vs_audio_pcm_usage_t usage, unsigned int gain_q16);

/** 绑定用途的生产进程 TGID；0 禁用绑定，本地音乐只允许当前进程。返回 0 或 -EINVAL。 */
int vs_audio_pcm_bind_process(vs_audio_pcm_usage_t usage, int tgid);

#ifdef __cplusplus
}
#endif

#endif
