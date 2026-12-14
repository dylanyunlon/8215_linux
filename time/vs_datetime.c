#include "../vehicle_services.h"
#include "vs_datetime_internal.h"
#include "../events/vs_events.h"
#include <errno.h>
#include <string.h>
#include <time.h>

#define VS_DATETIME_SUBSCRIBERS 8

/** 整个通知模块由同一消费线程拥有，借用 context 不跨线程调用。 */
typedef struct {
    vs_datetime_subscription_t handle;
    vs_datetime_cb_t callback;
    void *context;
} datetime_observer_t;

static datetime_observer_t s_observers[VS_DATETIME_SUBSCRIBERS];
static vs_datetime_subscription_t s_next_handle;
static bool s_dispatching;
static bool s_valid;
static bool s_probe_valid;
static time_t s_probe_second;
static int64_t s_epoch_minute;
static vs_datetime_t s_last;

/** 时钟是到期事件源；首帧/校时主动触发，其后仅在下个分钟边界执行。 */
static void dispatch_event(void *context)
{
    (void)context;
    (void)vs_datetime_dispatch();
    for (size_t index = 0; index < VS_DATETIME_SUBSCRIBERS; ++index) {
        if (s_observers[index].handle != 0) {
            time_t now = time(NULL);
            uint32_t delay =
                s_valid && now != (time_t)-1 ? (uint32_t)(60 - (now % 60 + 60) % 60) * 1000 : 1000;
            vs_events_schedule(VS_EVENT_DATETIME, delay);
            return;
        }
    }
}

int vs_datetime_subscribe(vs_datetime_cb_t callback, void *context, vs_datetime_subscription_t *out)
{
    if (callback == NULL || out == NULL) {
        return -EINVAL;
    }
    if (s_next_handle == UINT32_MAX) {
        return -ENOSPC;
    }
    for (size_t index = 0; index < VS_DATETIME_SUBSCRIBERS; ++index) {
        if (s_observers[index].handle == 0) {
            s_observers[index].handle = ++s_next_handle;
            s_observers[index].callback = callback;
            s_observers[index].context = context;
            *out = s_observers[index].handle;
            vs_events_bind(VS_EVENT_DATETIME, dispatch_event, NULL);
            vs_events_raise(VS_EVENT_DATETIME);
            return 0;
        }
    }
    return -ENOSPC;
}

int vs_datetime_unsubscribe(vs_datetime_subscription_t subscription)
{
    if (subscription == 0) {
        return -EINVAL;
    }
    for (size_t index = 0; index < VS_DATETIME_SUBSCRIBERS; ++index) {
        if (s_observers[index].handle == subscription) {
            memset(&s_observers[index], 0, sizeof(s_observers[index]));
            bool subscribed = false;
            for (size_t slot = 0; slot < VS_DATETIME_SUBSCRIBERS; ++slot)
                subscribed = subscribed || s_observers[slot].handle != 0;
            if (!subscribed)
                vs_events_bind(VS_EVENT_DATETIME, NULL, NULL);
            return 0;
        }
    }
    return -ENOENT;
}

int vs_datetime_dispatch(void)
{
    vs_datetime_subscription_t handles[VS_DATETIME_SUBSCRIBERS];
    vs_datetime_t value;
    size_t count = 0;
    int dispatched = 0;
    if (s_dispatching) {
        return -EBUSY;
    }
    for (size_t index = 0; index < VS_DATETIME_SUBSCRIBERS; ++index) {
        handles[index] = s_observers[index].handle;
        if (handles[index] != 0) {
            ++count;
        }
    }
    if (count == 0) {
        return 0;
    }
    time_t seconds = time(NULL);
    if (seconds == (time_t)-1 || (s_probe_valid && seconds == s_probe_second)) {
        return 0;
    }
    s_probe_valid = true;
    s_probe_second = seconds;
    int64_t minute = (int64_t)seconds / 60;
    if (s_valid && minute == s_epoch_minute) {
        return 0;
    }
    if (vs_datetime_get(&value) != 0) {
        return 0;
    }
    bool changed = !s_valid || value.year != s_last.year || value.month != s_last.month ||
                   value.day != s_last.day || value.hour != s_last.hour ||
                   value.minute != s_last.minute;
    s_valid = true;
    s_epoch_minute = minute;
    s_last = value;
    if (!changed) {
        return 0;
    }
    s_dispatching = true;
    for (size_t index = 0; index < VS_DATETIME_SUBSCRIBERS; ++index) {
        datetime_observer_t entry = s_observers[index];
        if (entry.handle != 0 && entry.handle == handles[index]) {
            entry.callback(&value, entry.context);
            ++dispatched;
        }
    }
    s_dispatching = false;
    return dispatched;
}

void vs_datetime_events_reset(void)
{
    vs_events_bind(VS_EVENT_DATETIME, NULL, NULL);
    memset(s_observers, 0, sizeof(s_observers));
    s_valid = false;
    s_probe_valid = false;
}
