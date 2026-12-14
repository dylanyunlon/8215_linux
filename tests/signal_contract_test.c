#include "../signal/vs_signal_internal.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <pthread.h>
#include <stdio.h>

/** 无 UI、无硬件的后端夹具；验证公共核心，而不是链接 PC 服务替身。 */
static int32_t s_backend_value;
static int s_calls;
static int32_t s_last;
static vs_subscription_t s_self;
static vs_subscription_t s_other;

int vs_backend_signal_read(vs_signal_e id, int32_t *out)
{
    (void)id;
    *out = s_backend_value;
    return VS_SIGNAL_OK;
}

static void count_signal(vs_signal_e id, int32_t value, void *context)
{
    int *calls = context;

    (void)id;
    ++*calls;
    s_last = value;
}

static void cancel_signal(vs_signal_e id, int32_t value, void *context)
{
    (void)id;
    (void)value;
    (void)context;
    ++s_calls;
    assert(vs_signal_dispatch() == VS_SIGNAL_ERR_BUSY);
    assert(vs_signal_unsubscribe(s_other) == VS_SIGNAL_OK);
    assert(vs_signal_unsubscribe(s_self) == VS_SIGNAL_OK);
    vs_signal_publish(VS_SIGNAL_RPM, 42);
}

static void *produce_signals(void *context)
{
    (void)context;
    for (int32_t value = 0; value < 20000; ++value) {
        vs_signal_publish(VS_SIGNAL_SPEED, value);
    }
    return NULL;
}

int main(void)
{
    int32_t output = 77;
    int speed_calls = 0;
    int rpm_calls = 0;
    vs_subscription_t speed;
    vs_subscription_t rpm;
    vs_subscription_t handles[8];
    vs_subscription_t unchanged = 123;
    pthread_t producer;

    assert(vs_signal_read(VS_SIGNAL_SPEED, &output) == VS_SIGNAL_ERR_NOT_READY);
    assert(output == 77);
    assert(vs_signal_dispatch() == VS_SIGNAL_ERR_NOT_READY);
    assert(vs_signal_subscribe(VS_SIGNAL_SPEED, count_signal, &s_calls, &unchanged) ==
           VS_SIGNAL_ERR_NOT_READY);
    assert(unchanged == 123);
    vs_signal_publish(VS_SIGNAL_SPEED, 1);
    vs_signal_runtime_start();
    assert(vs_signal_dispatch() == 0);
    assert(vs_signal_read((vs_signal_e)-1, &output) == VS_SIGNAL_ERR_ARGUMENT);
    assert(vs_signal_read(VS_SIGNAL_COUNT, &output) == VS_SIGNAL_ERR_ARGUMENT);
    assert(vs_signal_read(VS_SIGNAL_SPEED, NULL) == VS_SIGNAL_ERR_ARGUMENT);
    assert(output == 77);
    s_backend_value = 0;
    assert(vs_signal_read(VS_SIGNAL_SPEED, &output) == VS_SIGNAL_OK && output == 0);
    assert(vs_signal_subscribe(VS_SIGNAL_SPEED, NULL, NULL, &speed) ==
           VS_SIGNAL_ERR_ARGUMENT);
    assert(vs_signal_subscribe(VS_SIGNAL_SPEED, count_signal, &speed_calls, &speed) == 0);
    assert(vs_signal_subscribe(VS_SIGNAL_RPM, count_signal, &rpm_calls, &rpm) == 0);
    vs_signal_runtime_start();
    vs_signal_publish(VS_SIGNAL_SPEED, 1);
    vs_signal_publish(VS_SIGNAL_SPEED, 2);
    vs_signal_publish(VS_SIGNAL_RPM, 3);
    assert(speed_calls == 0 && rpm_calls == 0);
    assert(vs_signal_dispatch() == 2);
    assert(speed_calls == 1 && rpm_calls == 1);
    assert(vs_signal_unsubscribe(speed) == 0);
    assert(vs_signal_unsubscribe(speed) == VS_SIGNAL_ERR_NOT_FOUND);
    vs_signal_publish(VS_SIGNAL_SPEED, 4);
    assert(vs_signal_dispatch() == 0);
    assert(vs_signal_unsubscribe(rpm) == 0);
    for (unsigned index = 0; index < 8; ++index) {
        assert(vs_signal_subscribe(VS_SIGNAL_COUNT, count_signal, &s_calls,
                                   &handles[index]) == 0);
    }
    assert(vs_signal_subscribe(VS_SIGNAL_COUNT, count_signal, &s_calls, &unchanged) ==
           VS_SIGNAL_ERR_CAPACITY);
    assert(unchanged == 123);
    vs_signal_runtime_stop();
    vs_signal_runtime_start();
    assert(vs_signal_unsubscribe(handles[0]) == VS_SIGNAL_ERR_NOT_FOUND);
    assert(vs_signal_subscribe(VS_SIGNAL_COUNT, cancel_signal, NULL, &s_self) == 0);
    assert(vs_signal_subscribe(VS_SIGNAL_COUNT, count_signal, &s_calls, &s_other) == 0);
    vs_signal_publish(VS_SIGNAL_SPEED, 9);
    assert(vs_signal_dispatch() == 1);
    assert(s_calls == 1);
    assert(vs_signal_subscribe(VS_SIGNAL_RPM, count_signal, &rpm_calls, &rpm) == 0);
    assert(vs_signal_dispatch() == 0);
    vs_signal_publish(VS_SIGNAL_RPM, 43);
    assert(vs_signal_dispatch() == 1 && s_last == 43);
    assert(vs_signal_unsubscribe(rpm) == 0);
    assert(vs_signal_subscribe(VS_SIGNAL_SPEED, count_signal, &speed_calls, &speed) == 0);
    assert(pthread_create(&producer, NULL, produce_signals, NULL) == 0);
    for (unsigned index = 0; index < 20000; ++index) {
        assert(vs_signal_dispatch() >= 0);
    }
    assert(pthread_join(producer, NULL) == 0);
    assert(vs_signal_dispatch() >= 0);
    assert(s_last == 19999);
    vs_signal_publish(VS_SIGNAL_SPEED, 99);
    vs_signal_runtime_stop();
    vs_signal_runtime_start();
    assert(vs_signal_dispatch() == 0);
    vs_signal_runtime_stop();
    puts("VS signal contract: PASS");
    return 0;
}
