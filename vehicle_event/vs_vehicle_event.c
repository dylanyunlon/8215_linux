#include "vs_vehicle_event.h"
#include "vs_vehicle_event_internal.h"
#include "../events/vs_events.h"
#include <mw/coms_mcu.h>
#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <string.h>

#define QUEUE_CAPACITY 64u
#define SUBSCRIBER_LIMIT 8u

typedef struct {
    vs_vehicle_event_subscription_t handle;
    vs_vehicle_event_type_e filter;
    uint64_t after_sequence;
    uint64_t after_dropped;
    vs_vehicle_event_cb_t callback;
    void *context;
} subscriber_t;

/* 静态存储保证注销底层回调后已取得函数快照的迟到调用不访问释放内存。 */
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static bool s_running;
static bool s_dispatching;
static vs_vehicle_event_t s_queue[QUEUE_CAPACITY];
static unsigned s_head;
static vs_vehicle_event_stats_t s_stats;
static uint64_t s_reported_dropped;
static subscriber_t s_subscribers[SUBSCRIBER_LIMIT];
static vs_vehicle_event_subscription_t s_next_handle;

bool vs_vehicle_event_runtime_running(void)
{
    bool running;
    pthread_mutex_lock(&s_lock);
    running = s_running;
    pthread_mutex_unlock(&s_lock);
    return running;
}

static void on_mcu_event(const coms_mcu_event_t *source)
{
    vs_vehicle_event_t event = {0};
    if (source == NULL)
        return;
    switch (source->type) {
    case COMS_EVENT_EXECUTION_RESULT:
        event.type = VS_VEHICLE_EVENT_EXECUTION_RESULT;
        event.data.execution_result.original_msg_id = source->data.execution_result.original_msg_id;
        event.data.execution_result.original_seq = source->data.execution_result.original_seq;
        switch (source->data.execution_result.result) {
        case COMS_ACK_SUCCESS: event.data.execution_result.result = VS_VEHICLE_RESULT_SUCCESS; break;
        case COMS_ACK_FAILURE: event.data.execution_result.result = VS_VEHICLE_RESULT_FAILURE; break;
        case COMS_ACK_UNSUPPORTED: event.data.execution_result.result = VS_VEHICLE_RESULT_UNSUPPORTED; break;
        case COMS_ACK_INVALID_PARAM: event.data.execution_result.result = VS_VEHICLE_RESULT_INVALID_PARAM; break;
        case COMS_ACK_BUSY: event.data.execution_result.result = VS_VEHICLE_RESULT_BUSY; break;
        case COMS_ACK_STATE_NOT_ALLOWED: event.data.execution_result.result = VS_VEHICLE_RESULT_STATE_NOT_ALLOWED; break;
        case COMS_ACK_PERMISSION_DENIED: event.data.execution_result.result = VS_VEHICLE_RESULT_PERMISSION_DENIED; break;
        default: return;
        }
        break;
    case COMS_EVENT_CHARGER_FAULT:
        event.type = VS_VEHICLE_EVENT_CHARGER_FAULT;
        event.data.charger_fault.fault_code = source->data.charger_fault.fault_code;
        switch (source->data.charger_fault.event_code) {
        case COMS_CHARGER_FAULT_RAISED:
            event.data.charger_fault.transition = VS_VEHICLE_FAULT_RAISED;
            break;
        case COMS_CHARGER_FAULT_RECOVERED:
            event.data.charger_fault.transition = VS_VEHICLE_FAULT_RECOVERED;
            break;
        default: return;
        }
        switch (source->data.charger_fault.severity) {
        case 0: event.data.charger_fault.severity = VS_VEHICLE_SEVERITY_INFO; break;
        case 1: event.data.charger_fault.severity = VS_VEHICLE_SEVERITY_WARNING; break;
        case 2: event.data.charger_fault.severity = VS_VEHICLE_SEVERITY_CRITICAL; break;
        default: event.data.charger_fault.severity = VS_VEHICLE_SEVERITY_UNKNOWN; break;
        }
        break;
    default:
        return;
    }
    pthread_mutex_lock(&s_lock);
    if (s_running) {
        event.sequence = ++s_stats.received;
        if (s_stats.queued == QUEUE_CAPACITY) {
            ++s_stats.dropped;
        } else {
            s_queue[(s_head + s_stats.queued) % QUEUE_CAPACITY] = event;
            ++s_stats.queued;
            if (s_stats.queued > s_stats.high_watermark)
                s_stats.high_watermark = s_stats.queued;
        }
        /* 与 stop 串行，避免停止清槽后迟到 raise；执行器不持锁调用服务。 */
        vs_events_raise(VS_EVENT_VEHICLE_EVENT);
    }
    pthread_mutex_unlock(&s_lock);
}

static void dispatch(void *context)
{
    vs_vehicle_event_subscription_t handles[SUBSCRIBER_LIMIT];
    unsigned count;
    uint64_t dropped;
    (void)context;
    if (s_dispatching)
        return;
    pthread_mutex_lock(&s_lock);
    count = s_running ? s_stats.queued : 0;
    dropped = s_stats.dropped;
    pthread_mutex_unlock(&s_lock);
    for (unsigned i = 0; i < SUBSCRIBER_LIMIT; ++i)
        handles[i] = s_subscribers[i].handle;
    s_dispatching = true;
    /* 只消费进入本轮时的条数，生产者新加入的事件由下一轮处理。 */
    for (unsigned n = 0; n < count; ++n) {
        vs_vehicle_event_t event;
        pthread_mutex_lock(&s_lock);
        event = s_queue[s_head];
        s_head = (s_head + 1) % QUEUE_CAPACITY;
        --s_stats.queued;
        pthread_mutex_unlock(&s_lock);
        for (unsigned i = 0; i < SUBSCRIBER_LIMIT; ++i) {
            subscriber_t entry = s_subscribers[i];
            if (handles[i] != 0 && handles[i] == entry.handle &&
                event.sequence > entry.after_sequence &&
                (entry.filter == VS_VEHICLE_EVENT_COUNT || entry.filter == event.type))
                entry.callback(&event, entry.context);
        }
    }
    if (dropped > s_reported_dropped) {
        vs_vehicle_event_t event = {0};
        event.type = VS_VEHICLE_EVENT_OVERFLOW;
        event.data.overflow.dropped_total = dropped;
        s_reported_dropped = dropped;
        for (unsigned i = 0; i < SUBSCRIBER_LIMIT; ++i) {
            subscriber_t entry = s_subscribers[i];
            if (handles[i] != 0 && handles[i] == entry.handle && dropped > entry.after_dropped)
                entry.callback(&event, entry.context);
        }
    }
    s_dispatching = false;
}

int vs_vehicle_event_runtime_start(void)
{
    if (vs_vehicle_event_runtime_running())
        return 0;
    vs_events_bind(VS_EVENT_VEHICLE_EVENT, dispatch, NULL);
    pthread_mutex_lock(&s_lock);
    memset(&s_stats, 0, sizeof(s_stats));
    s_head = 0;
    s_reported_dropped = 0;
    s_running = true;
    pthread_mutex_unlock(&s_lock);
    if (coms_mcu_set_event_cb(on_mcu_event) != 0) {
        vs_vehicle_event_runtime_stop();
        return -ENOTSUP;
    }
    return 0;
}

void vs_vehicle_event_runtime_stop(void)
{
    pthread_mutex_lock(&s_lock);
    s_running = false;
    s_stats.queued = 0;
    s_head = 0;
    pthread_mutex_unlock(&s_lock);
    (void)coms_mcu_set_event_cb(NULL);
    vs_events_bind(VS_EVENT_VEHICLE_EVENT, NULL, NULL);
    memset(s_subscribers, 0, sizeof(s_subscribers));
}

int vs_vehicle_event_subscribe(vs_vehicle_event_type_e filter, vs_vehicle_event_cb_t callback,
                               void *context, vs_vehicle_event_subscription_t *out)
{
    if ((unsigned)filter > VS_VEHICLE_EVENT_COUNT || callback == NULL || out == NULL)
        return -EINVAL;
    if (!vs_vehicle_event_runtime_running())
        return -EAGAIN;
    for (unsigned i = 0; i < SUBSCRIBER_LIMIT; ++i) {
        subscriber_t *entry = &s_subscribers[i];
        if (entry->handle == 0 && s_next_handle != UINT32_MAX) {
            entry->handle = ++s_next_handle;
            entry->filter = filter;
            entry->callback = callback;
            entry->context = context;
            pthread_mutex_lock(&s_lock);
            entry->after_sequence = s_stats.received;
            entry->after_dropped = s_stats.dropped;
            pthread_mutex_unlock(&s_lock);
            *out = entry->handle;
            return 0;
        }
    }
    return -ENOSPC;
}

int vs_vehicle_event_unsubscribe(vs_vehicle_event_subscription_t subscription)
{
    if (subscription == 0)
        return -EINVAL;
    for (unsigned i = 0; i < SUBSCRIBER_LIMIT; ++i) {
        if (s_subscribers[i].handle == subscription) {
            memset(&s_subscribers[i], 0, sizeof(s_subscribers[i]));
            return 0;
        }
    }
    return -ENOENT;
}

int vs_vehicle_event_get_stats(vs_vehicle_event_stats_t *out)
{
    if (out == NULL)
        return -EINVAL;
    pthread_mutex_lock(&s_lock);
    *out = s_stats;
    pthread_mutex_unlock(&s_lock);
    return 0;
}
