#include "vs_events.h"
#include <stdbool.h>
#include <errno.h>
#include <stddef.h>
#include <pthread.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

/** 绑定由唯一消费线程维护；pending/deadline 由锁保护，生产者不访问借用 context。 */
typedef struct {
    vs_event_cb_t callback; /**< 消费线程拥有；NULL 表示不消费该槽。 */
    void *context;          /**< 借用指针，仅在消费线程回调期间访问。 */
    bool pending;           /**< 已收到来源变化提示，由消费线程原子取走。 */
    bool scheduled;         /**< 是否存在一次性到期任务。 */
    uint64_t deadline_ms;   /**< 单调时钟毫秒，到期后清除 scheduled。 */
    uint64_t revision; /**< 绑定代数，防止本轮旧任务调用重新注册的对象。 */
} event_slot_t;

static event_slot_t s_slots[VS_EVENT_COUNT];

/** 锁保护的短任务队列，取走后释放槽；无堆分配，不持有应用业务类型。 */
static struct {
    vs_event_cb_t callback;
    void *context;
} s_tasks[16];
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_wake = PTHREAD_COND_INITIALIZER;
static bool s_dispatching;

uint64_t vs_events_now_ms(void)
{
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec value;
    clock_gettime(CLOCK_MONOTONIC, &value);
    return (uint64_t)value.tv_sec * 1000 + (uint64_t)value.tv_nsec / 1000000;
#endif
}

void vs_events_bind(vs_event_t event, vs_event_cb_t callback, void *context)
{
    if ((unsigned)event >= VS_EVENT_COUNT)
        return;
    pthread_mutex_lock(&s_lock);
    if (s_slots[event].callback != callback || s_slots[event].context != context)
        ++s_slots[event].revision;
    s_slots[event].callback = callback;
    s_slots[event].context = context;
    if (callback == NULL) {
        s_slots[event].pending = false;
        s_slots[event].scheduled = false;
    }
    pthread_cond_signal(&s_wake);
    pthread_mutex_unlock(&s_lock);
}

void vs_events_raise(vs_event_t event)
{
    if ((unsigned)event >= VS_EVENT_COUNT)
        return;
    pthread_mutex_lock(&s_lock);
    s_slots[event].pending = true;
    pthread_cond_signal(&s_wake);
    pthread_mutex_unlock(&s_lock);
}

void vs_events_schedule(vs_event_t event, uint32_t delay_ms)
{
    if ((unsigned)event >= VS_EVENT_COUNT)
        return;
    pthread_mutex_lock(&s_lock);
    uint64_t deadline = vs_events_now_ms() + delay_ms;
    if (!s_slots[event].scheduled || deadline < s_slots[event].deadline_ms)
        s_slots[event].deadline_ms = deadline;
    s_slots[event].scheduled = true;
    pthread_cond_signal(&s_wake);
    pthread_mutex_unlock(&s_lock);
}

int vs_events_post(vs_event_cb_t callback, void *context)
{
    if (callback == NULL)
        return -EINVAL;
    pthread_mutex_lock(&s_lock);
    int available = -1;
    for (unsigned index = 0; index < 16; ++index) {
        if (s_tasks[index].callback == callback && s_tasks[index].context == context) {
            pthread_mutex_unlock(&s_lock);
            return 0;
        }
        if (available < 0 && s_tasks[index].callback == NULL)
            available = (int)index;
    }
    if (available >= 0) {
        s_tasks[available].callback = callback;
        s_tasks[available].context = context;
        pthread_cond_signal(&s_wake);
    }
    pthread_mutex_unlock(&s_lock);
    return available >= 0 ? 0 : -ENOSPC;
}

int vs_events_dispatch(void)
{
    vs_event_cb_t tasks[16];
    void *contexts[16];
    bool ready[VS_EVENT_COUNT];
    uint64_t revisions[VS_EVENT_COUNT];
    int count = 0;
    if (s_dispatching)
        return -1;
    pthread_mutex_lock(&s_lock);
    uint64_t now = vs_events_now_ms();
    for (unsigned index = 0; index < VS_EVENT_COUNT; ++index) {
        event_slot_t *slot = &s_slots[index];
        bool due = slot->scheduled && slot->deadline_ms <= now;
        revisions[index] = slot->revision;
        ready[index] = slot->callback != NULL && (slot->pending || due);
        if (ready[index]) {
            slot->pending = false;
            if (due)
                slot->scheduled = false;
        }
    }
    for (unsigned index = 0; index < 16; ++index) {
        tasks[index] = s_tasks[index].callback;
        contexts[index] = s_tasks[index].context;
        s_tasks[index].callback = NULL;
        s_tasks[index].context = NULL;
    }
    pthread_mutex_unlock(&s_lock);
    s_dispatching = true;
    for (unsigned index = 0; index < VS_EVENT_COUNT; ++index) {
        if (ready[index] && s_slots[index].callback != NULL &&
            revisions[index] == s_slots[index].revision) {
            s_slots[index].callback(s_slots[index].context);
            ++count;
        }
    }
    for (unsigned index = 0; index < 16; ++index) {
        if (tasks[index] != NULL) {
            tasks[index](contexts[index]);
            ++count;
        }
    }
    s_dispatching = false;
    return count;
}

void vs_events_wait(uint32_t timeout_ms)
{
    pthread_mutex_lock(&s_lock);
    uint64_t end = vs_events_now_ms() + timeout_ms;
    for (;;) {
        uint64_t now = vs_events_now_ms();
        uint64_t next = end;
        for (unsigned index = 0; index < VS_EVENT_COUNT; ++index) {
            event_slot_t *slot = &s_slots[index];
            if (slot->callback == NULL)
                continue;
            if (slot->pending) {
                next = now;
                break;
            }
            if (slot->scheduled && slot->deadline_ms < next)
                next = slot->deadline_ms;
        }
        for (unsigned index = 0; index < 16; ++index) {
            if (s_tasks[index].callback != NULL) {
                next = now;
                break;
            }
        }
        if (next <= now)
            break;
        if (timeout_ms == UINT32_MAX && next == end) {
            pthread_cond_wait(&s_wake, &s_lock);
        } else {
            struct timespec deadline;
#ifdef _WIN32
            timespec_get(&deadline, TIME_UTC);
#else
            clock_gettime(CLOCK_REALTIME, &deadline);
#endif
            uint64_t nanos = (uint64_t)deadline.tv_nsec + (next - now) * 1000000;
            deadline.tv_sec += (time_t)(nanos / 1000000000);
            deadline.tv_nsec = (long)(nanos % 1000000000);
            pthread_cond_timedwait(&s_wake, &s_lock, &deadline);
        }
    }
    pthread_mutex_unlock(&s_lock);
}
