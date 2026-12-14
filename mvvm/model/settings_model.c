#include "settings_model.h"
#include "vehicle_services.h"
#include <audio/vs_audio.h>
#include <settings/vs_settings.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SETTINGS_MODEL_OBSERVERS 8

/** 消费线程持有订阅及快照，来源线程通过 VS 事件队列交接。 */
typedef struct {
    unsigned handle;
    settings_model_changed_cb_t callback;
    void *context;
} settings_observer_t;

static settings_model_t s_model;
static settings_observer_t s_observers[SETTINGS_MODEL_OBSERVERS];
static unsigned s_next_handle;
static unsigned s_users;
static vs_setting_subscription_t s_setting_subscription;
static unsigned s_runtime_subscription;

/** 固定本轮句柄，允许回调注销，不向回调中新注册的消费者派发旧事件。 */
static void notify(unsigned changes)
{
    unsigned handles[SETTINGS_MODEL_OBSERVERS];
    for (unsigned index = 0; index < SETTINGS_MODEL_OBSERVERS; ++index) {
        handles[index] = s_observers[index].handle;
    }
    for (unsigned index = 0; changes != 0 && index < SETTINGS_MODEL_OBSERVERS; ++index) {
        settings_observer_t entry = s_observers[index];
        if (entry.handle != 0 && entry.handle == handles[index]) {
            entry.callback(changes, entry.context);
        }
    }
}

/** 更新值及有效性，失败不把旧值作为有效状态继续展示。 */
static unsigned update_integer(int *target, unsigned bit, int value, bool valid)
{
    bool was_valid = (s_model.valid & bit) != 0;
    unsigned changes = was_valid != valid || (valid && *target != value) ? bit : 0;
    if (valid) {
        *target = value;
        s_model.valid |= bit;
    } else {
        s_model.valid &= ~bit;
    }
    return changes;
}

/** 仅读取事件对应来源；亮度和自动模式共享一次硬件快照。 */
static unsigned read_runtime(unsigned sources)
{
    unsigned changes = 0;
    int value = 0;
    if (sources & VS_SETTINGS_RUNTIME_VOLUME) {
        bool valid = vs_audio_get_volume(&value) == 0 && value >= 0 && value <= 100;
        changes |= update_integer(&s_model.volume, SETTINGS_MODEL_VOLUME, value, valid);
    }
    if (sources & VS_SETTINGS_RUNTIME_BRIGHTNESS) {
        bool automatic = false;
        bool valid = vs_brightness_get(&value, &automatic) == 0 && value >= 0 && value <= 100;
        changes |= update_integer(&s_model.brightness, SETTINGS_MODEL_BRIGHTNESS, value, valid);
        bool was_valid = (s_model.valid & SETTINGS_MODEL_AUTOMATIC) != 0;
        if (was_valid != valid || (valid && s_model.automatic != automatic)) {
            changes |= SETTINGS_MODEL_AUTOMATIC;
        }
        if (valid) {
            s_model.automatic = automatic;
            s_model.valid |= SETTINGS_MODEL_AUTOMATIC;
        } else {
            s_model.valid &= ~SETTINGS_MODEL_AUTOMATIC;
        }
    }
    return changes;
}

/** 成功保存事件携带真实值，消费线程更新 Model 后才通知 VM。 */
static void setting_changed(vs_setting_e key, int32_t value, void *context)
{
    unsigned changes = 0;
    (void)context;
    switch (key) {
    case VS_SETTING_NAVIGATION_VOLUME:
        changes = update_integer(&s_model.navigation_volume, SETTINGS_MODEL_NAVIGATION_VOLUME,
                                 value, true);
        break;
    case VS_SETTING_CALL_VOLUME:
        changes = update_integer(&s_model.call_volume, SETTINGS_MODEL_CALL_VOLUME, value, true);
        break;
    case VS_SETTING_RING_VOLUME:
        changes = update_integer(&s_model.ring_volume, SETTINGS_MODEL_RING_VOLUME, value, true);
        break;
    case VS_SETTING_LANGUAGE:
        changes = update_integer(&s_model.language, SETTINGS_MODEL_LANGUAGE, value, true);
        break;
    case VS_SETTING_UNIT:
        changes = update_integer(&s_model.unit, SETTINGS_MODEL_UNIT, value, true);
        break;
    case VS_SETTING_THEME:
        changes = update_integer(&s_model.theme, SETTINGS_MODEL_THEME, value, true);
        break;
    case VS_SETTING_BRIGHTNESS:
        changes = read_runtime(VS_SETTINGS_RUNTIME_BRIGHTNESS);
        break;
    default:
        break;
    }
    notify(changes);
}

/** 运行来源在消费线程更新共享快照，所有 VM 看到同一份状态。 */
static void runtime_changed(unsigned sources, void *context)
{
    (void)context;
    notify(read_runtime(sources));
}

/** 最后一个消费者退出或注册失败时释放来源，避免残留借用指针。 */
static void stop_sources(void)
{
    if (s_setting_subscription != 0) {
        (void)vs_setting_unsubscribe(s_setting_subscription);
        s_setting_subscription = 0;
    }
    if (s_runtime_subscription != 0) {
        (void)vs_settings_runtime_unsubscribe(s_runtime_subscription);
        s_runtime_subscription = 0;
    }
}

/** 先订阅再首次读取，注册失败完整回滚；字段失败由 valid 单独表达。 */
static int start_sources(void)
{
    int result = vs_setting_subscribe(VS_SETTING_COUNT, setting_changed, NULL,
                                      &s_setting_subscription);
    if (result == 0) {
        result = vs_settings_runtime_subscribe(runtime_changed, NULL, &s_runtime_subscription);
    }
    if (result != 0) {
        stop_sources();
        return result;
    }
    memset(&s_model, 0, sizeof(s_model));
    int32_t value;
    if (vs_setting_read(VS_SETTING_NAVIGATION_VOLUME, &value) == 0) {
        (void)update_integer(&s_model.navigation_volume, SETTINGS_MODEL_NAVIGATION_VOLUME,
                             value, true);
    }
    if (vs_setting_read(VS_SETTING_CALL_VOLUME, &value) == 0) {
        (void)update_integer(&s_model.call_volume, SETTINGS_MODEL_CALL_VOLUME, value, true);
    }
    if (vs_setting_read(VS_SETTING_RING_VOLUME, &value) == 0) {
        (void)update_integer(&s_model.ring_volume, SETTINGS_MODEL_RING_VOLUME, value, true);
    }
    if (vs_setting_read(VS_SETTING_LANGUAGE, &value) == 0) {
        (void)update_integer(&s_model.language, SETTINGS_MODEL_LANGUAGE, value, true);
    }
    if (vs_setting_read(VS_SETTING_UNIT, &value) == 0) {
        (void)update_integer(&s_model.unit, SETTINGS_MODEL_UNIT, value, true);
    }
    if (vs_setting_read(VS_SETTING_THEME, &value) == 0) {
        (void)update_integer(&s_model.theme, SETTINGS_MODEL_THEME, value, true);
    }
    (void)read_runtime(VS_SETTINGS_RUNTIME_VOLUME | VS_SETTINGS_RUNTIME_BRIGHTNESS);
    const char *version = vs_soc_version();
    if (version != NULL && version[0] != '\0') {
        (void)snprintf(s_model.version, sizeof(s_model.version), "%s", version);
        s_model.valid |= SETTINGS_MODEL_VERSION;
    }
    return 0;
}

int settings_model_subscribe(settings_model_changed_cb_t callback, void *context, unsigned *out)
{
    if (callback == NULL || out == NULL) {
        return -EINVAL;
    }
    if (s_next_handle == UINT_MAX) {
        return -ENOSPC;
    }
    for (unsigned index = 0; index < SETTINGS_MODEL_OBSERVERS; ++index) {
        if (s_observers[index].handle == 0) {
            if (s_users == 0) {
                int result = start_sources();
                if (result != 0) {
                    return result;
                }
            }
            s_observers[index] = (settings_observer_t){++s_next_handle, callback, context};
            ++s_users;
            *out = s_next_handle;
            return 0;
        }
    }
    return -ENOSPC;
}

int settings_model_unsubscribe(unsigned subscription)
{
    if (subscription == 0) {
        return -EINVAL;
    }
    for (unsigned index = 0; index < SETTINGS_MODEL_OBSERVERS; ++index) {
        if (s_observers[index].handle == subscription) {
            memset(&s_observers[index], 0, sizeof(s_observers[index]));
            if (--s_users == 0) {
                stop_sources();
            }
            return 0;
        }
    }
    return -ENOENT;
}

const settings_model_t *settings_model_get(void)
{
    return &s_model;
}
