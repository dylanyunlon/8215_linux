#include "vehicle_model.h"
#include <errno.h>
#include <string.h>

#define VEHICLE_MODEL_OBSERVERS 8

/** 固定观察表不分配堆内存；句柄代数避免回调内注销重绑被本轮误通知。 */
typedef struct {
    uint32_t id;
    vehicle_model_changed_cb_t callback;
    void *context;
} model_observer_t;

static vehicle_model_t s_model;
static model_observer_t s_observers[VEHICLE_MODEL_OBSERVERS];
static uint32_t s_next_id;
static uint32_t s_signal_subscription;
static uint32_t s_setting_subscription;
static uint32_t s_clock_subscription;
static unsigned s_users;

static void notify(vehicle_model_change_t change, vs_signal_e signal)
{
    model_observer_t pending[VEHICLE_MODEL_OBSERVERS];
    memcpy(pending, s_observers, sizeof(pending));
    for (unsigned index = 0; index < VEHICLE_MODEL_OBSERVERS; ++index) {
        if (pending[index].id != 0 && s_observers[index].id == pending[index].id) {
            pending[index].callback(&s_model, change, signal, pending[index].context);
        }
    }
}

static void signal_changed(vs_signal_e signal, int32_t value, void *context)
{
    (void)context;
    if ((unsigned)signal >= VS_SIGNAL_COUNT) {
        return;
    }
    if (!s_model.valid[signal] || s_model.signals[signal] != value) {
        s_model.signals[signal] = value;
        s_model.valid[signal] = true;
        notify(VEHICLE_MODEL_SIGNAL, signal);
    }
}

static void setting_changed(vs_setting_e key, int32_t value, void *context)
{
    (void)key;
    (void)context;
    if (!s_model.unit_valid || s_model.unit != value) {
        s_model.unit = value;
        s_model.unit_valid = true;
        notify(VEHICLE_MODEL_UNIT, VS_SIGNAL_COUNT);
    }
}

static void clock_changed(const vs_datetime_t *value, void *context)
{
    (void)context;
    s_model.clock = *value;
    s_model.clock_valid = true;
    notify(VEHICLE_MODEL_CLOCK, VS_SIGNAL_COUNT);
}

/** 部分启动失败也走同一清理路径，避免留下独立 VS 订阅。 */
static void stop_services(void)
{
    if (s_signal_subscription != 0) {
        (void)vs_signal_unsubscribe(s_signal_subscription);
        s_signal_subscription = 0;
    }
    if (s_setting_subscription != 0) {
        (void)vs_setting_unsubscribe(s_setting_subscription);
        s_setting_subscription = 0;
    }
    if (s_clock_subscription != 0) {
        (void)vs_datetime_unsubscribe(s_clock_subscription);
        s_clock_subscription = 0;
    }
}

static int start_services(void)
{
    memset(&s_model, 0, sizeof(s_model));
    int result = vs_signal_subscribe(VS_SIGNAL_COUNT, signal_changed, NULL, &s_signal_subscription);
    if (result == 0) {
        result =
            vs_setting_subscribe(VS_SETTING_UNIT, setting_changed, NULL, &s_setting_subscription);
    }
    if (result == 0) {
        result = vs_datetime_subscribe(clock_changed, NULL, &s_clock_subscription);
    }
    if (result != 0) {
        stop_services();
        return result;
    }
    for (unsigned index = 0; index < VS_SIGNAL_COUNT; ++index) {
        s_model.valid[index] = vs_signal_read((vs_signal_e)index, &s_model.signals[index]) == 0;
    }
    s_model.unit_valid = vs_setting_read(VS_SETTING_UNIT, &s_model.unit) == 0;
    s_model.clock_valid = vs_datetime_get(&s_model.clock) == 0;
    return 0;
}

int vehicle_model_subscribe(vehicle_model_changed_cb_t cb, void *context, uint32_t *out)
{
    if (cb == NULL || out == NULL) {
        return -EINVAL;
    }
    for (unsigned index = 0; index < VEHICLE_MODEL_OBSERVERS; ++index) {
        if (s_observers[index].id != 0) {
            continue;
        }
        if (s_users == 0) {
            int result = start_services();
            if (result != 0) {
                return result;
            }
        }
        do {
            ++s_next_id;
        } while (s_next_id == 0);
        s_observers[index] = (model_observer_t){s_next_id, cb, context};
        ++s_users;
        *out = s_next_id;
        return 0;
    }
    return -ENOSPC;
}

int vehicle_model_unsubscribe(uint32_t subscription)
{
    if (subscription == 0) {
        return -EINVAL;
    }
    for (unsigned index = 0; index < VEHICLE_MODEL_OBSERVERS; ++index) {
        if (s_observers[index].id == subscription) {
            memset(&s_observers[index], 0, sizeof(s_observers[index]));
            if (--s_users == 0) {
                stop_services();
            }
            return 0;
        }
    }
    return -ENOENT;
}

const vehicle_model_t *vehicle_model_get(void)
{
    return &s_model;
}
