#include "../events/vs_events.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdbool.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

static unsigned calls;
#ifdef _WIN32
static DWORD consumer;
#else
static pthread_t consumer;
#endif
static bool repost;
static bool replace;
static bool bind_same;
static int task_contexts[17];
static unsigned task_calls;
static bool tasks_from_worker;
static bool task_repost;

static void count_task(void *context)
{
    assert(context != NULL);
    ++task_calls;
    if (task_repost) {
        task_repost = false;
        assert(vs_events_post(count_task, context) == 0);
        assert(vs_events_dispatch() < 0);
    }
}

static void consume(void *context)
{
#ifdef _WIN32
    assert(GetCurrentThreadId() == consumer);
#else
    assert(pthread_equal(pthread_self(), consumer));
#endif
    assert(context == &calls);
    ++calls;
    if (repost) {
        repost = false;
        vs_events_raise(VS_EVENT_SIGNAL);
        assert(vs_events_dispatch() < 0);
    }
    if (bind_same) {
        bind_same = false;
        vs_events_bind(VS_EVENT_SETTING, consume, &calls);
    }
    if (replace) {
        replace = false;
        vs_events_bind(VS_EVENT_SETTING, NULL, NULL);
        vs_events_bind(VS_EVENT_SETTING, consume, &calls);
    }
}

static void *producer(void *context)
{
    (void)context;
#ifdef _WIN32
    Sleep(30);
#else
    usleep(30000);
#endif
    for (unsigned index = 0; index < 10000; ++index) {
        if (tasks_from_worker)
            assert(vs_events_post(count_task, &task_contexts[0]) == 0);
        else
            vs_events_raise(VS_EVENT_SIGNAL);
    }
    return NULL;
}

int main(void)
{
    uint64_t before = vs_events_now_ms();
    assert(vs_events_now_ms() >= before);
#ifdef _WIN32
    consumer = GetCurrentThreadId();
#else
    consumer = pthread_self();
#endif
    vs_events_bind(VS_EVENT_SIGNAL, consume, &calls);
    assert(vs_events_dispatch() == 0);
    for (unsigned index = 0; index < 10000; ++index)
        vs_events_raise(VS_EVENT_SIGNAL);
    vs_events_wait(1000);
    assert(vs_events_dispatch() == 1 && calls == 1);
    for (unsigned index = 0; index < 1000; ++index)
        assert(vs_events_dispatch() == 0);
    repost = true;
    vs_events_raise(VS_EVENT_SIGNAL);
    assert(vs_events_dispatch() == 1 && calls == 2);
    assert(vs_events_dispatch() == 1 && calls == 3);
    pthread_t worker;
    assert(pthread_create(&worker, NULL, producer, NULL) == 0);
    vs_events_wait(UINT32_MAX);
    assert(pthread_join(worker, NULL) == 0);
    assert(vs_events_dispatch() == 1 && calls == 4);
    vs_events_schedule(VS_EVENT_SIGNAL, 25);
    vs_events_schedule(VS_EVENT_SIGNAL, 1000);
    assert(vs_events_dispatch() == 0);
    vs_events_wait(2000);
    assert(vs_events_dispatch() == 1 && calls == 5);
    vs_events_raise(VS_EVENT_SIGNAL);
    vs_events_schedule(VS_EVENT_SIGNAL, 0);
    vs_events_bind(VS_EVENT_SIGNAL, NULL, NULL);
    assert(vs_events_dispatch() == 0 && calls == 5);
    vs_events_raise(VS_EVENT_SIGNAL);
    vs_events_bind(VS_EVENT_SIGNAL, consume, &calls);
    assert(vs_events_dispatch() == 1 && calls == 6);
    vs_events_bind(VS_EVENT_SETTING, consume, &calls);
    replace = true;
    vs_events_raise(VS_EVENT_SIGNAL);
    vs_events_raise(VS_EVENT_SETTING);
    assert(vs_events_dispatch() == 1 && calls == 7);
    bind_same = true;
    vs_events_raise(VS_EVENT_SIGNAL);
    vs_events_raise(VS_EVENT_SETTING);
    assert(vs_events_dispatch() == 2 && calls == 9);
    vs_events_bind(VS_EVENT_SIGNAL, NULL, NULL);
    vs_events_bind(VS_EVENT_SETTING, NULL, NULL);
    vs_events_wait(1);
    assert(vs_events_dispatch() == 0);
    assert(vs_events_post(NULL, NULL) < 0);
    for (unsigned index = 0; index < 10000; ++index)
        assert(vs_events_post(consume, &calls) == 0);
    vs_events_wait(UINT32_MAX);
    assert(vs_events_dispatch() == 1 && calls == 10);
    assert(vs_events_dispatch() == 0);
    for (unsigned index = 0; index < 16; ++index)
        assert(vs_events_post(count_task, &task_contexts[index]) == 0);
    assert(vs_events_post(count_task, &task_contexts[16]) < 0);
    assert(vs_events_dispatch() == 16 && task_calls == 16);
    assert(vs_events_post(count_task, &task_contexts[16]) == 0);
    assert(vs_events_dispatch() == 1 && task_calls == 17);
    tasks_from_worker = true;
    assert(pthread_create(&worker, NULL, producer, NULL) == 0);
    vs_events_wait(UINT32_MAX);
    assert(pthread_join(worker, NULL) == 0);
    assert(vs_events_dispatch() == 1 && task_calls == 18);
    task_repost = true;
    assert(vs_events_post(count_task, &task_contexts[0]) == 0);
    assert(vs_events_dispatch() == 1 && task_calls == 19);
    assert(vs_events_dispatch() == 1 && task_calls == 20);
    puts("events_contract_test: PASS (wake, coalesce, deadlines, lifecycle, consumer thread)");
    return 0;
}
