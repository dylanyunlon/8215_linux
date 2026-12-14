#include "vs_settings_internal.h"
#include "../events/vs_events.h"
#include "../vehicle_services.h"

#include <stddef.h>
#include <string.h>
#include <pthread.h>

#define VS_SETTING_SUBSCRIBERS 8

/** 订阅表仅消费线程访问；来源线程只更新锁保护的待派发值。 */
typedef struct {
    vs_setting_subscription_t handle;
    vs_setting_e filter;
    uint64_t after_revision;
    vs_setting_cb_t callback;
    void *context;
} setting_observer_t;

static pthread_mutex_t s_events_lock = PTHREAD_MUTEX_INITIALIZER;
static setting_observer_t s_observers[VS_SETTING_SUBSCRIBERS];
static vs_setting_subscription_t s_next_handle;
static bool s_dispatching;
static bool s_pending[VS_SETTING_COUNT];
static int32_t s_values[VS_SETTING_COUNT];
static uint64_t s_revisions[VS_SETTING_COUNT];
static uint64_t s_revision;

/** 订阅表仅消费线程访问，待派发位由来源线程在锁内提交。 */
typedef struct {
    unsigned handle;
    vs_settings_runtime_cb_t callback;
    void *context;
} runtime_observer_t;

static runtime_observer_t s_runtime_observers[VS_SETTING_SUBSCRIBERS];
static unsigned s_runtime_next;
static unsigned s_runtime_pending;

/** 固定本轮句柄，回调可注销自身或后续订阅而不访问失效上下文。 */
static void runtime_dispatch(void)
{
    unsigned handles[VS_SETTING_SUBSCRIBERS];
    pthread_mutex_lock(&s_events_lock);
    unsigned changes = s_runtime_pending;
    s_runtime_pending = 0;
    pthread_mutex_unlock(&s_events_lock);
    for (size_t index = 0; index < VS_SETTING_SUBSCRIBERS; ++index) {
        handles[index] = s_runtime_observers[index].handle;
    }
    for (size_t index = 0; changes != 0 && index < VS_SETTING_SUBSCRIBERS; ++index) {
        runtime_observer_t entry = s_runtime_observers[index];
        if (entry.handle != 0 && entry.handle == handles[index]) {
            entry.callback(changes, entry.context);
        }
    }
}

static void setting_publish(vs_setting_e key, int32_t value)
{
    pthread_mutex_lock(&s_events_lock);
    s_values[key] = value;
    s_revisions[key] = ++s_revision;
    s_pending[key] = true;
    pthread_mutex_unlock(&s_events_lock);
    vs_events_raise(VS_EVENT_SETTING);
}

static void dispatch_event(void *context)
{
    (void)context;
    (void)vs_setting_dispatch();
    runtime_dispatch();
}

int vs_settings_runtime_subscribe(vs_settings_runtime_cb_t callback, void *context, unsigned *out)
{
    if (callback == NULL || out == NULL) {
        return VS_SETTING_ERR_ARGUMENT;
    }
    if (s_runtime_next == UINT32_MAX) {
        return VS_SETTING_ERR_CAPACITY;
    }
    for (size_t index = 0; index < VS_SETTING_SUBSCRIBERS; ++index) {
        if (s_runtime_observers[index].handle == 0) {
            vs_events_bind(VS_EVENT_SETTING, dispatch_event, NULL);
            s_runtime_observers[index] = (runtime_observer_t){++s_runtime_next, callback, context};
            *out = s_runtime_next;
            return 0;
        }
    }
    return VS_SETTING_ERR_CAPACITY;
}

int vs_settings_runtime_unsubscribe(unsigned subscription)
{
    if (subscription == 0) {
        return VS_SETTING_ERR_ARGUMENT;
    }
    for (size_t index = 0; index < VS_SETTING_SUBSCRIBERS; ++index) {
        if (s_runtime_observers[index].handle == subscription) {
            memset(&s_runtime_observers[index], 0, sizeof(s_runtime_observers[index]));
            return 0;
        }
    }
    return VS_SETTING_ERR_NOT_FOUND;
}

void vs_settings_runtime_notify(unsigned changes)
{
    changes &= VS_SETTINGS_RUNTIME_VOLUME | VS_SETTINGS_RUNTIME_BRIGHTNESS;
    if (changes == 0) {
        return;
    }
    pthread_mutex_lock(&s_events_lock);
    s_runtime_pending |= changes;
    pthread_mutex_unlock(&s_events_lock);
    vs_events_raise(VS_EVENT_SETTING);
}

/** 每个公共键的最大合法值；全部键的最小值均为 0。 */
static const int32_t s_maximum[VS_SETTING_COUNT] = {1, 1, 5, 2, 1, 100, 100, 100, 100};

static int setting_valid(vs_setting_e key, int32_t value)
{
    return (unsigned)key < VS_SETTING_COUNT && value >= 0 && value <= s_maximum[key];
}

int vs_setting_read(vs_setting_e key, int32_t *out)
{
    int32_t value;
    int result;

    if ((unsigned)key >= VS_SETTING_COUNT || out == NULL) {
        return VS_SETTING_ERR_ARGUMENT;
    }
    if (!vs_usr_param_ready()) {
        return VS_SETTING_ERR_NOT_READY;
    }
    result = vs_backend_setting_read(key, &value);
    if (result != VS_SETTING_OK) {
        return result;
    }
    if (!setting_valid(key, value)) {
        return VS_SETTING_ERR_BACKEND;
    }
    *out = value;
    return VS_SETTING_OK;
}

int vs_setting_write(vs_setting_e key, int32_t value)
{
    if (!setting_valid(key, value)) {
        return VS_SETTING_ERR_ARGUMENT;
    }
    if (!vs_usr_param_ready()) {
        return VS_SETTING_ERR_NOT_READY;
    }
    int result = vs_backend_setting_write(key, value);
    if (result == VS_SETTING_OK) {
        setting_publish(key, value);
    }
    return result;
}

int vs_setting_subscribe(vs_setting_e key, vs_setting_cb_t callback, void *context,
                         vs_setting_subscription_t *out)
{
    if ((unsigned)key > VS_SETTING_COUNT || callback == NULL || out == NULL) {
        return VS_SETTING_ERR_ARGUMENT;
    }
    if (s_next_handle == UINT32_MAX) {
        return VS_SETTING_ERR_CAPACITY;
    }
    for (size_t index = 0; index < VS_SETTING_SUBSCRIBERS; ++index) {
        setting_observer_t *entry = &s_observers[index];
        if (entry->handle == 0) {
            vs_events_bind(VS_EVENT_SETTING, dispatch_event, NULL);
            entry->handle = ++s_next_handle;
            entry->filter = key;
            entry->callback = callback;
            entry->context = context;
            pthread_mutex_lock(&s_events_lock);
            entry->after_revision = s_revision;
            pthread_mutex_unlock(&s_events_lock);
            *out = entry->handle;
            return VS_SETTING_OK;
        }
    }
    return VS_SETTING_ERR_CAPACITY;
}

int vs_setting_unsubscribe(vs_setting_subscription_t subscription)
{
    if (subscription == 0) {
        return VS_SETTING_ERR_ARGUMENT;
    }
    for (size_t index = 0; index < VS_SETTING_SUBSCRIBERS; ++index) {
        if (s_observers[index].handle == subscription) {
            memset(&s_observers[index], 0, sizeof(s_observers[index]));
            return VS_SETTING_OK;
        }
    }
    return VS_SETTING_ERR_NOT_FOUND;
}

int vs_setting_dispatch(void)
{
    bool pending[VS_SETTING_COUNT];
    int32_t values[VS_SETTING_COUNT];
    uint64_t revisions[VS_SETTING_COUNT];
    vs_setting_subscription_t handles[VS_SETTING_SUBSCRIBERS];
    int dispatched = 0;
    if (s_dispatching) {
        return VS_SETTING_ERR_BUSY;
    }
    pthread_mutex_lock(&s_events_lock);
    memcpy(pending, s_pending, sizeof(pending));
    memcpy(values, s_values, sizeof(values));
    memcpy(revisions, s_revisions, sizeof(revisions));
    memset(s_pending, 0, sizeof(s_pending));
    pthread_mutex_unlock(&s_events_lock);
    for (size_t index = 0; index < VS_SETTING_SUBSCRIBERS; ++index) {
        handles[index] = s_observers[index].handle;
    }
    s_dispatching = true;
    for (int key = 0; key < VS_SETTING_COUNT; ++key) {
        if (!pending[key]) {
            continue;
        }
        for (size_t index = 0; index < VS_SETTING_SUBSCRIBERS; ++index) {
            setting_observer_t entry = s_observers[index];
            if (entry.handle != 0 && entry.handle == handles[index] &&
                revisions[key] > entry.after_revision &&
                (entry.filter == VS_SETTING_COUNT || entry.filter == (vs_setting_e)key)) {
                entry.callback((vs_setting_e)key, values[key], entry.context);
                ++dispatched;
            }
        }
    }
    s_dispatching = false;
    return dispatched;
}

void vs_settings_events_reset(void)
{
    vs_events_bind(VS_EVENT_SETTING, NULL, NULL);
    pthread_mutex_lock(&s_events_lock);
    memset(s_pending, 0, sizeof(s_pending));
    pthread_mutex_unlock(&s_events_lock);
    memset(s_observers, 0, sizeof(s_observers));
    pthread_mutex_lock(&s_events_lock);
    s_runtime_pending = 0;
    pthread_mutex_unlock(&s_events_lock);
    memset(s_runtime_observers, 0, sizeof(s_runtime_observers));
}
