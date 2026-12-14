#include "vs_signal_internal.h"
#include "../events/vs_events.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <pthread.h>

#define VS_SUBSCRIBER_LIMIT 8

static const vs_signal_descriptor_t s_dictionary[] = {
#define VS_SIGNAL_ENTRY(symbol, number, name, unit) {VS_SIGNAL_##symbol, name, unit},
#include "vs_signals.def"
#undef VS_SIGNAL_ENTRY
};

/** 消费线程拥有订阅表；来源线程只访问锁保护的待派发状态。 */
typedef struct {
    vs_subscription_t handle; /**< 0 为闲置；生命周期内不复用已发出的句柄。 */
    vs_signal_e filter;       /**< COUNT 为全部信号，其余为单个信号编号。 */
    uint64_t after_revision; /**< 仅接收注册后发布的值，不补发旧队列。 */
    vs_signal_cb_t callback;
    void *context;           /**< 借用指针，注销后不再访问。 */
} vs_subscriber_t;

static pthread_mutex_t s_pending_lock = PTHREAD_MUTEX_INITIALIZER;
static bool s_running;
static bool s_dispatching;
static bool s_pending[VS_SIGNAL_COUNT];
static int32_t s_values[VS_SIGNAL_COUNT];
static uint64_t s_revisions[VS_SIGNAL_COUNT];
static uint64_t s_revision;
static vs_subscriber_t s_subscribers[VS_SUBSCRIBER_LIMIT];
static vs_subscription_t s_next_handle;

static bool signal_valid(vs_signal_e id)
{
    return (unsigned)id < VS_SIGNAL_COUNT;
}

const vs_signal_descriptor_t *vs_signal_descriptor(vs_signal_e id)
{
    return signal_valid(id) ? &s_dictionary[id] : NULL;
}

static bool runtime_running(void)
{
    bool running;

    pthread_mutex_lock(&s_pending_lock);
    running = s_running;
    pthread_mutex_unlock(&s_pending_lock);
    return running;
}

static void dispatch_event(void *context)
{
    (void)context;
    (void)vs_signal_dispatch();
}

void vs_signal_runtime_start(void)
{
    vs_events_bind(VS_EVENT_SIGNAL, dispatch_event, NULL);
    pthread_mutex_lock(&s_pending_lock);
    s_running = true;
    pthread_mutex_unlock(&s_pending_lock);
}

void vs_signal_runtime_stop(void)
{
    vs_events_bind(VS_EVENT_SIGNAL, NULL, NULL);
    pthread_mutex_lock(&s_pending_lock);
    s_running = false;
    memset(s_pending, 0, sizeof(s_pending));
    pthread_mutex_unlock(&s_pending_lock);
    memset(s_subscribers, 0, sizeof(s_subscribers));
}

void vs_signal_publish(vs_signal_e id, int32_t value)
{
    if (!signal_valid(id)) {
        return;
    }
    pthread_mutex_lock(&s_pending_lock);
    if (s_running) {
        s_values[id] = value;
        s_revisions[id] = ++s_revision;
        s_pending[id] = true;
    }
    pthread_mutex_unlock(&s_pending_lock);
    vs_events_raise(VS_EVENT_SIGNAL);
}

int vs_signal_read(vs_signal_e id, int32_t *out)
{
    int32_t value;
    int result;

    if (!signal_valid(id) || out == NULL) {
        return VS_SIGNAL_ERR_ARGUMENT;
    }
    if (!runtime_running()) {
        return VS_SIGNAL_ERR_NOT_READY;
    }
    result = vs_backend_signal_read(id, &value);
    if (result == VS_SIGNAL_OK) {
        *out = value;
    }
    return result;
}

int32_t vs_signal_get(vs_signal_e id)
{
    int32_t value = 0;

    (void)vs_signal_read(id, &value);
    return value;
}

int vs_signal_subscribe(vs_signal_e filter, vs_signal_cb_t cb, void *context,
                        vs_subscription_t *out)
{
    if ((filter != VS_SIGNAL_COUNT && !signal_valid(filter)) || cb == NULL || out == NULL) {
        return VS_SIGNAL_ERR_ARGUMENT;
    }
    if (!runtime_running()) {
        return VS_SIGNAL_ERR_NOT_READY;
    }
    for (unsigned index = 0; index < VS_SUBSCRIBER_LIMIT; ++index) {
        vs_subscriber_t *entry = &s_subscribers[index];
        if (entry->handle == 0 && s_next_handle != UINT32_MAX) {
            entry->handle = ++s_next_handle;
            entry->filter = filter;
            entry->callback = cb;
            entry->context = context;
            pthread_mutex_lock(&s_pending_lock);
            entry->after_revision = s_revision;
            pthread_mutex_unlock(&s_pending_lock);
            *out = entry->handle;
            return VS_SIGNAL_OK;
        }
    }
    return VS_SIGNAL_ERR_CAPACITY;
}

int vs_signal_unsubscribe(vs_subscription_t subscription)
{
    if (subscription == 0) {
        return VS_SIGNAL_ERR_ARGUMENT;
    }
    for (unsigned index = 0; index < VS_SUBSCRIBER_LIMIT; ++index) {
        if (s_subscribers[index].handle == subscription) {
            memset(&s_subscribers[index], 0, sizeof(s_subscribers[index]));
            return VS_SIGNAL_OK;
        }
    }
    return VS_SIGNAL_ERR_NOT_FOUND;
}

int vs_signal_dispatch(void)
{
    bool pending[VS_SIGNAL_COUNT];
    int32_t values[VS_SIGNAL_COUNT];
    uint64_t revisions[VS_SIGNAL_COUNT];
    vs_subscription_t handles[VS_SUBSCRIBER_LIMIT];
    int dispatched = 0;

    if (s_dispatching) {
        return VS_SIGNAL_ERR_BUSY;
    }
    pthread_mutex_lock(&s_pending_lock);
    if (!s_running) {
        pthread_mutex_unlock(&s_pending_lock);
        return VS_SIGNAL_ERR_NOT_READY;
    }
    memcpy(pending, s_pending, sizeof(pending));
    memcpy(values, s_values, sizeof(values));
    memcpy(revisions, s_revisions, sizeof(revisions));
    memset(s_pending, 0, sizeof(s_pending));
    pthread_mutex_unlock(&s_pending_lock);
    for (unsigned index = 0; index < VS_SUBSCRIBER_LIMIT; ++index) {
        handles[index] = s_subscribers[index].handle;
    }
    s_dispatching = true;
    for (unsigned signal = 0; signal < VS_SIGNAL_COUNT; ++signal) {
        if (!pending[signal]) {
            continue;
        }
        for (unsigned index = 0; index < VS_SUBSCRIBER_LIMIT; ++index) {
            vs_subscriber_t entry = s_subscribers[index];
            if (handles[index] != 0 && entry.handle == handles[index] &&
                revisions[signal] > entry.after_revision &&
                (entry.filter == VS_SIGNAL_COUNT || entry.filter == (vs_signal_e)signal)) {
                entry.callback((vs_signal_e)signal, values[signal], entry.context);
                ++dispatched;
            }
        }
    }
    s_dispatching = false;
    return dispatched;
}
