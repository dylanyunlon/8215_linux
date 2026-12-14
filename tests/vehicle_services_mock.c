/**
 * @file vehicle_services_mock.c
 * @brief 可选车辆信号模拟源；默认不开启，使用 HCN_VS_MOCK 显式启用。
 */

#define _POSIX_C_SOURCE 200809L

#include "vehicle_services_mock.h"

#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#ifndef HCN_VS_MOCK_DEFAULT
#define HCN_VS_MOCK_DEFAULT 0
#endif

#define MOCK_PERIOD_MS 100
#define MOCK_CYCLE_MS 30000u

static pthread_t s_thread;
static bool s_thread_started = false;
static bool s_active = false;
static bool s_stop = false;
static vs_mock_emit_fn s_emit = NULL;
static int32_t s_values[VS_SIGNAL_COUNT];

static uint64_t monotonic_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
}

static bool env_flag(const char *name, bool fallback)
{
    const char *value = getenv(name);

    if (value == NULL || value[0] == '\0') {
        return fallback;
    }
    if (strcmp(value, "1") == 0 || strcasecmp(value, "on") == 0 || strcasecmp(value, "true") == 0 ||
        strcasecmp(value, "yes") == 0) {
        return true;
    }
    if (strcmp(value, "0") == 0 || strcasecmp(value, "off") == 0 ||
        strcasecmp(value, "false") == 0 || strcasecmp(value, "no") == 0) {
        return false;
    }
    return fallback;
}

static int32_t clamp_i32(int32_t value, int32_t low, int32_t high)
{
    if (value < low)
        return low;
    if (value > high)
        return high;
    return value;
}

/* One 30 s scenario: N -> D(0..90 km/h) -> N -> R. */
/* 生成确定性的循环场景，方便复现速度、挡位与电量绑定；不模拟真实硬件协议。 */
static void compute_values(uint64_t elapsed_ms, int32_t *speed, int32_t *rpm, int32_t *gear,
                           int32_t *power, int32_t *battery)
{
    const uint32_t cycle = (uint32_t)(elapsed_ms % MOCK_CYCLE_MS);
    const double t = (double)cycle / 1000.0;
    int32_t spd = 0;
    int32_t g = 0;
    int32_t r;
    int32_t p;
    int32_t batt;

    if (t < 2.0) {
        g = 0;
        spd = 0;
    } else if (t < 24.0) {
        const double u = (t - 2.0) / 22.0;
        g = 1;
        spd = (int32_t)(90.0 * (1.0 - cos(M_PI * u)) / 2.0 + 0.5);
    } else if (t < 26.0) {
        g = 0;
        spd = 0;
    } else {
        const double u = (t - 26.0) / 4.0;
        g = 2;
        spd = (int32_t)(8.0 * sin(M_PI * u) + 0.5);
    }

    if (g == 1) {
        r = 900 + spd * 32;
    } else if (g == 2) {
        r = 800 + spd * 45;
    } else {
        r = 800 + (int32_t)(20.0 * (0.5 + 0.5 * sin(2.0 * M_PI * t / 2.0)));
    }

    if (g == 1) {
        p = 10 + spd * 7 / 10;
    } else if (g == 2) {
        p = 5 + spd * 2;
    } else {
        p = 3;
    }

    batt = 95 - (int32_t)(((elapsed_ms / 1000u) % 60u) * 25u / 60u);

    *speed = clamp_i32(spd, 0, 999);
    *rpm = clamp_i32(r, 750, 6000);
    *gear = clamp_i32(g, 0, 2);
    *power = clamp_i32(p, 0, 999);
    *battery = clamp_i32(batt, 0, 100);
}

/* 仅在值变化时原子更新快照并通知订阅者，避免每周期重复刷新 UI。 */
static void publish_value(vs_signal_e id, int32_t value)
{
    int32_t old;
    vs_mock_emit_fn emit;

    if ((unsigned)id >= (unsigned)VS_SIGNAL_COUNT) {
        return;
    }

    old = __atomic_exchange_n(&s_values[id], value, __ATOMIC_RELAXED);
    if (old == value) {
        return;
    }

    emit = s_emit;
    if (emit != NULL) {
        emit(id, value);
    }
}

/* 独立线程周期发布场景；退出标志与查询快照通过原子访问共享。 */
static void *mock_thread(void *arg)
{
    const uint64_t start = monotonic_ms();
    struct timespec period;

    (void)arg;
    period.tv_sec = 0;
    period.tv_nsec = MOCK_PERIOD_MS * 1000000L;

    while (!__atomic_load_n(&s_stop, __ATOMIC_ACQUIRE)) {
        const uint64_t elapsed = monotonic_ms() - start;
        int32_t speed;
        int32_t rpm;
        int32_t gear;
        int32_t power;
        int32_t battery;

        compute_values(elapsed, &speed, &rpm, &gear, &power, &battery);
        publish_value(VS_SIGNAL_SPEED, speed);
        publish_value(VS_SIGNAL_RPM, rpm);
        publish_value(VS_SIGNAL_GEAR, gear);
        publish_value(VS_SIGNAL_POWER, power);
        publish_value(VS_SIGNAL_BATTERY, battery);
        publish_value(VS_SIGNAL_WIFI, (int32_t)((elapsed / 2000u) % 5u));
        publish_value(VS_SIGNAL_CELLULAR_SIGNAL, (int32_t)((elapsed / 2000u) % 5u));
        publish_value(VS_SIGNAL_BT_CONNECTED, 1);

        nanosleep(&period, NULL);
    }

    return NULL;
}

/* 环境开关优先于编译默认值；关闭时保持真实信号路径。 */
bool vs_mock_start(vs_mock_emit_fn emit)
{
    int32_t speed;
    int32_t rpm;
    int32_t gear;
    int32_t power;
    int32_t battery;

    if (__atomic_load_n(&s_active, __ATOMIC_ACQUIRE)) {
        return true;
    }
    if (emit == NULL || !env_flag("HCN_VS_MOCK", HCN_VS_MOCK_DEFAULT != 0)) {
        return false;
    }

    compute_values(0, &speed, &rpm, &gear, &power, &battery);
    __atomic_store_n(&s_values[VS_SIGNAL_SPEED], speed, __ATOMIC_RELAXED);
    __atomic_store_n(&s_values[VS_SIGNAL_RPM], rpm, __ATOMIC_RELAXED);
    __atomic_store_n(&s_values[VS_SIGNAL_GEAR], gear, __ATOMIC_RELAXED);
    __atomic_store_n(&s_values[VS_SIGNAL_POWER], power, __ATOMIC_RELAXED);
    __atomic_store_n(&s_values[VS_SIGNAL_BATTERY], battery, __ATOMIC_RELAXED);
    __atomic_store_n(&s_values[VS_SIGNAL_WIFI], 4, __ATOMIC_RELAXED);
    __atomic_store_n(&s_values[VS_SIGNAL_CELLULAR_SIGNAL], 4, __ATOMIC_RELAXED);
    __atomic_store_n(&s_values[VS_SIGNAL_BT_CONNECTED], 1, __ATOMIC_RELAXED);

    s_emit = emit;
    __atomic_store_n(&s_stop, false, __ATOMIC_RELEASE);
    __atomic_store_n(&s_active, true, __ATOMIC_RELEASE);

    if (pthread_create(&s_thread, NULL, mock_thread, NULL) != 0) {
        __atomic_store_n(&s_active, false, __ATOMIC_RELEASE);
        s_emit = NULL;
        fprintf(stderr, "[vs] vehicle mock: pthread_create failed\n");
        return false;
    }

    s_thread_started = true;
    printf("[vs] vehicle mock enabled: cycle=30s period=%dms\n", MOCK_PERIOD_MS);
    printf(
        "[vs] vehicle mock initial: speed=%d rpm=%d gear=%d power=%d battery=%d wifi=4 signal=4 bt=1\n",
        speed, rpm, gear, power, battery);
    return true;
}

/* 通知退出并等待线程回收，返回后不再产生 mock 回调。 */
void vs_mock_stop(void)
{
    if (s_thread_started) {
        __atomic_store_n(&s_stop, true, __ATOMIC_RELEASE);
        pthread_join(s_thread, NULL);
        s_thread_started = false;
    }

    s_emit = NULL;
    __atomic_store_n(&s_active, false, __ATOMIC_RELEASE);
}

/* 仅活动期间接管受支持信号，未接管时让门面继续读取中间件。 */
bool vs_mock_get(vs_signal_e id, int32_t *out)
{
    if (out == NULL || (unsigned)id >= (unsigned)VS_SIGNAL_COUNT) {
        return false;
    }
    if (!__atomic_load_n(&s_active, __ATOMIC_ACQUIRE)) {
        return false;
    }

    switch (id) {
    case VS_SIGNAL_SPEED:
    case VS_SIGNAL_RPM:
    case VS_SIGNAL_GEAR:
    case VS_SIGNAL_POWER:
    case VS_SIGNAL_BATTERY:
    case VS_SIGNAL_WIFI:
    case VS_SIGNAL_CELLULAR_SIGNAL:
    case VS_SIGNAL_BT_CONNECTED:
        break;
    default:
        return false;
    }

    *out = __atomic_load_n(&s_values[id], __ATOMIC_RELAXED);
    return true;
}
