/**
 * @file vehicle_services.c
 * @brief 中间件服务门面：信号转换、参数读写与设备服务转发。
 *
 * 来源线程只投递信号，应用回调由消费线程调用 vs_signal_dispatch 派发。
 * 生命周期、订阅与派发由同一消费线程串行执行。
 */

#include <stddef.h>
#include <errno.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>

#include "vehicle_services.h"
#include "events/vs_events.h"
#include "signal/vs_signal_internal.h"
#include "vehicle_event/vs_vehicle_event_internal.h"
#include "settings/vs_settings_internal.h"
#include "time/vs_datetime_internal.h"
#include "tests/vehicle_services_mock.h"

#include <mw/vehicle_param.h>
#include <mw/mw_init.h>
#include <mw/mw_display_mode.h>
#include <mw/msg_manage.h>
#include <mw/set_param.h>
#include <mw/usr_backlight.h>
#include <mw/usr_utils.h>
#include <mw/key_common.h>
#include <mw/dev_state.h>

static bool s_mw_inited = false;
static bool s_services_started;

#if MW_BL_PWM_ENABLE
/** 中间件持锁通知时只唤醒消费线程，硬件状态由 Model 在派发时读取。 */
static void brightness_changed(void *context)
{
    (void)context;
    vs_settings_runtime_notify(VS_SETTINGS_RUNTIME_BRIGHTNESS);
}
#endif

bool vs_has_capability(vs_capability_e capability)
{
    switch (capability) {
    case VS_CAP_SIGNALS:
    case VS_CAP_SETTINGS:
    case VS_CAP_RADIO:
    case VS_CAP_DVR:
        return true;
#if MW_BL_PWM_ENABLE
    case VS_CAP_BACKLIGHT:
        return true;
#endif
#if MW_LIGHT_SENSOR_ENABLE
    case VS_CAP_LIGHT_SENSOR:
        return true;
#endif
#if MW_MSG_MANAGE_ENABLE
    case VS_CAP_STORAGE:
        return true;
#endif
#if MW_ARM2_COM_ENABLE
    case VS_CAP_ARM2:
        return true;
#endif
    default:
        return false;
    }
}

#if MW_MSG_MANAGE_ENABLE
static void on_msg_media(msg_manage_media_event_e event, const msg_manage_media_info_t *info);
#endif

/* Map middleware signal IDs to the facade's stable UI-facing IDs. */
/* 仅映射门面对外支持的信号；未知底层 ID 不向 UI 派发。 */
static bool map_veh_signal(veh_data_e id, vs_signal_e *out)
{
    if (out == NULL) {
        return false;
    }
    switch (id) {
#define VS_SIGNAL_MAP(symbol, middleware)                                                          \
    case middleware:                                                                               \
        *out = VS_SIGNAL_##symbol;                                                                 \
        return true;
#include "signal/vs_signal_mw.def"
#undef VS_SIGNAL_MAP
    default:
        return false;
    }
}

/* Runs on the middleware writer thread: forward only, never block. */
static void on_vehicle_change(veh_data_e id, int32_t value)
{
    vs_signal_e signal;
    int32_t mock_value;
    if (!map_veh_signal(id, &signal))
        return;
    if (vs_mock_get(signal, &mock_value))
        return;
    vs_signal_publish(signal, value);
}

/* 引导与信号服务分开，重复初始化不会重新注册底层回调。 */
int vs_boot(void)
{
    if (!s_mw_inited) {
        if (mw_init() != 0) {
            return -1;
        }
        s_mw_inited = true;
    }

    return 0;
}

int vs_init(void)
{
    if (s_services_started) {
        return 0;
    }
    /* 在启动 MW parse 线程前接管事件入口；已有 vs_boot 的调用者不补放历史。 */
    int event_status = vs_vehicle_event_runtime_start();
    if (event_status != 0 && event_status != -ENOTSUP) {
        return -1;
    }
    if (vs_boot() != 0) {
        vs_vehicle_event_runtime_stop();
        return -1;
    }
#if MW_BL_PWM_ENABLE
    backlight_set_change_callback(brightness_changed, NULL);
    vs_settings_runtime_notify(VS_SETTINGS_RUNTIME_BRIGHTNESS);
#endif
    vs_signal_runtime_start();
    (void)vs_mock_start(vs_signal_publish);
    vehicle_param_set_change_cb(on_vehicle_change);
#if MW_MSG_MANAGE_ENABLE
    msg_manage_set_cb(on_msg_media);
#endif
    s_services_started = true;
    printf("vehicle services init success!\n");
    return 0;
}

/* 停止 mock 并解绑订阅，不销毁进程共享的中间件实例。 */
void vs_deinit(void)
{
    if (!s_services_started) {
        return;
    }
#if MW_BL_PWM_ENABLE
    backlight_set_change_callback(NULL, NULL);
#endif
    s_services_started = false;
    vs_vehicle_event_runtime_stop();
    vs_mock_stop();
    vs_signal_runtime_stop();
    vs_settings_events_reset();
    vs_datetime_events_reset();
    vehicle_param_set_change_cb(NULL);
#if MW_MSG_MANAGE_ENABLE
    msg_manage_remove_cb(on_msg_media);
#endif
}

int vs_datetime_get(vs_datetime_t *out)
{
    time_t now;
    struct tm lt;

    if (out == NULL)
        return -1;

    now = time(NULL);
    if (now == (time_t)-1)
        return -1;

#if defined(_WIN32)
    if (localtime_s(&lt, &now) != 0)
        return -1;
#else
    if (localtime_r(&now, &lt) == NULL)
        return -1;
#endif

    out->year = lt.tm_year + 1900;
    out->month = lt.tm_mon + 1;
    out->day = lt.tm_mday;
    out->hour = lt.tm_hour;
    out->minute = lt.tm_min;
    out->second = lt.tm_sec;
    return 0;
}

int vs_datetime_set(const vs_datetime_t *value)
{
    if (!value || value->year < 1970 || value->year > 9999 || value->month < 1 ||
        value->month > 12 || value->day < 1 || value->day > 31 || value->hour < 0 ||
        value->hour > 23 || value->minute < 0 || value->minute > 59 || value->second < 0 ||
        value->second > 59)
        return -EINVAL;
    struct tm local = {0};
    local.tm_year = value->year - 1900;
    local.tm_mon = value->month - 1;
    local.tm_mday = value->day;
    local.tm_hour = value->hour;
    local.tm_min = value->minute;
    local.tm_sec = value->second;
    local.tm_isdst = -1;
    time_t seconds = mktime(&local);
    if (seconds == (time_t)-1 || local.tm_year != value->year - 1900 ||
        local.tm_mon != value->month - 1 || local.tm_mday != value->day ||
        local.tm_hour != value->hour || local.tm_min != value->minute ||
        local.tm_sec != value->second)
        return -EINVAL;
#if defined(_WIN32)
    return -ENOTSUP;
#else
    struct timespec requested = {seconds, 0};
    if (clock_settime(CLOCK_REALTIME, &requested) != 0)
        return -errno;
    vs_events_raise(VS_EVENT_DATETIME);
    return 0;
#endif
}

int vs_light_status_get(vs_light_status_t *status)
{
    if (!status)
        return -1;
#if MW_LIGHT_SENSOR_ENABLE
    mw_light_status_t current_status;
    if (display_mode_get_light_status(&current_status) != 0)
        return -1;
    status->valid = current_status.valid;
    status->raw = current_status.raw;
    status->level = current_status.level;
    status->auto_mode = current_status.auto_mode;
    status->display_mode = current_status.display_mode;
    status->suggested_backlight_level = current_status.suggested_backlight_level;
    status->suggested_brightness_percent = current_status.suggested_brightness_percent;
    return 0;
#else
    memset(status, 0, sizeof(*status));
    status->auto_mode = 255;
    status->display_mode = 255;
    return -1;
#endif
}

/* 读取方向与变更方向使用同一信号集合，避免 UI 依赖中间件枚举。 */
static bool map_signal_to_veh(vs_signal_e id, veh_data_e *out)
{
    if (out == NULL) {
        return false;
    }
    switch (id) {
#define VS_SIGNAL_MAP(symbol, middleware)                                                          \
    case VS_SIGNAL_##symbol:                                                                       \
        *out = middleware;                                                                         \
        return true;
#include "signal/vs_signal_mw.def"
#undef VS_SIGNAL_MAP
    default:
        return false;
    }
}

int vs_backend_signal_read(vs_signal_e id, int32_t *out)
{
    veh_data_e veh_id;
    int32_t mock_value;

    if (vs_mock_get(id, &mock_value)) {
        *out = mock_value;
        return VS_SIGNAL_OK;
    }
    if (!map_signal_to_veh(id, &veh_id)) {
        return VS_SIGNAL_ERR_ARGUMENT;
    }
    *out = vehicle_get_data(veh_id);
    return VS_SIGNAL_OK;
}

int vs_ota_page_set(int state)
{
    if (state < 0 || state > 2) {
        return -1;
    }
    vehicle_set_data(VEH_ENTER_OTA_PAGE_STATE, state);
    return 0;
}

void vs_mileage_change_ack(void)
{
    vehicle_set_data(VEH_MILEAGE_CHANGE_MSG, 0);
}

#if MW_MSG_MANAGE_ENABLE
static void on_msg_media(msg_manage_media_event_e event, const msg_manage_media_info_t *info)
{
    printf("[vs] storage %s %s: %s -> %s (%s)\n",
           info->media_type == MW_MSG_MEDIA_SD    ? "SD"
           : info->media_type == MW_MSG_MEDIA_USB ? "USB"
                                                  : "UNKNOWN",
           event == MW_MSG_MEDIA_MOUNTED ? " mounted" : " unmounted", info->device,
           info->mount_point, info->fs_type);
}

int vs_storage_get_mounts(vs_storage_info_t *out, int cap)
{
    if (out == NULL || cap <= 0)
        return -1;

    msg_manage_media_info_t tmp[MW_MSG_MAX_DEVS];
    int want = (cap > MW_MSG_MAX_DEVS) ? MW_MSG_MAX_DEVS : cap;
    int n = msg_manage_get_mounts(tmp, want);
    if (n < 0)
        return -1;

    for (int i = 0; i < n; i++) {
        vs_storage_info_t *e = &out[i];
        memset(e, 0, sizeof(*e));
        strncpy(e->device, tmp[i].device, sizeof(e->device) - 1);
        strncpy(e->mount_point, tmp[i].mount_point, sizeof(e->mount_point) - 1);
        strncpy(e->fs_type, tmp[i].fs_type, sizeof(e->fs_type) - 1);
        e->media_type = (int)tmp[i].media_type;
    }
    return n;
}
#else
int vs_storage_get_mounts(vs_storage_info_t *out, int cap)
{
    (void)out;
    (void)cap;
    return -1;
}
#endif

/* 持久化恢复完成标志由中间件维护，VS 不缓存另一份默认参数。 */
bool vs_usr_param_ready(void)
{
    return get_recovery_usr_param();
}

/** 公共设置键只在后端翻译为中间件 ID，避免 void * 类型泄漏到应用。 */
static const usr_param_handle_e s_setting_ids[VS_SETTING_COUNT] = {
    USR_PARAM_LANGUAGE, USR_PARAM_MILE_FORMAT, USR_PARAM_BRIGHTNESS_LEVEL, USR_PARAM_THEME,
    USR_PARAM_BT_SWITCH, USR_PARAM_MEDIA_VOLUME, USR_PARAM_NAVIGATION_VOLUME,
    USR_PARAM_CALL_VOLUME, USR_PARAM_RING_VOLUME};

int vs_backend_setting_read(vs_setting_e key, int32_t *out)
{
    uint8_t value;

    if (!get_usr_param(s_setting_ids[key], &value)) {
        return VS_SETTING_ERR_BACKEND;
    }
    *out = value;
    return VS_SETTING_OK;
}

int vs_backend_setting_write(vs_setting_e key, int32_t value)
{
    uint8_t stored = (uint8_t)value;

    return set_usr_param(s_setting_ids[key], &stored) ? VS_SETTING_OK : VS_SETTING_ERR_BACKEND;
}

int vs_unit_get(void)
{
    int32_t value = 0;

    (void)vs_setting_read(VS_SETTING_UNIT, &value);
    return value;
}

int vs_unit_set(int unit)
{
    return vs_setting_write(VS_SETTING_UNIT, unit) == VS_SETTING_OK ? 0 : -1;
}

vs_theme_mode_e vs_theme_mode_get(void)
{
    int32_t value = VS_THEME_MODE_AUTO;

    (void)vs_setting_read(VS_SETTING_THEME, &value);
    return (vs_theme_mode_e)value;
}

int vs_theme_mode_set(vs_theme_mode_e mode)
{
    return vs_setting_write(VS_SETTING_THEME, mode) == VS_SETTING_OK ? 0 : -1;
}

int vs_language_set(uint8_t language)
{
    return vs_setting_write(VS_SETTING_LANGUAGE, language) == VS_SETTING_OK ? 0 : -1;
}

uint8_t vs_language_get(void)
{
    int32_t value = 0;

    (void)vs_setting_read(VS_SETTING_LANGUAGE, &value);
    return (uint8_t)value;
}

#ifndef MW_BL_PWM_ENABLE
#define MW_BL_PWM_ENABLE 0
#endif

#if MW_BL_PWM_ENABLE
int vs_brightness_set_percent(int percent)
{
    if (percent < 0 || percent > 100)
        return -1;
    return backlight_set_manual_percent((uint8_t)percent);
}

int vs_brightness_get(int *percent, bool *auto_enabled)
{
    uint8_t value;
    bool enabled;
    if (!percent || !auto_enabled)
        return -1;
    int result = backlight_get_state(&value, &enabled);
    if (result == 0) {
        *percent = value;
        *auto_enabled = enabled;
    }
    return result;
}

int vs_brightness_set_auto(bool enabled)
{
    return backlight_set_auto(enabled);
}

void vs_backlight_set(int level)
{
    set_backlight_level((uint8_t)level);
}
#else
int vs_brightness_set_percent(int percent)
{
    (void)percent;
    return -1;
}
int vs_brightness_get(int *percent, bool *auto_enabled)
{
    (void)percent;
    (void)auto_enabled;
    return -1;
}
int vs_brightness_set_auto(bool enabled)
{
    (void)enabled;
    return -1;
}
void vs_backlight_set(int level)
{
    (void)level;
}
#endif

const char *vs_soc_version(void)
{
    return get_soc_version();
}

int vs_key_cb_set(vs_key_cb_t cb)
{
    return set_key_event_cb(cb);
}

void vs_boot_anim_set(int state)
{
    set_boot_animation_status((animation_state_e)state);
}

int vs_boot_anim_get(void)
{
    return (int)get_boot_animation_status();
}

void vs_check_self_set(int state)
{
    set_check_self_state((check_self_state_e)state);
}

int vs_check_self_get(void)
{
    return (int)get_check_self_state();
}

#if MW_ARM2_COM_ENABLE
#include <mw/dualarm.h>

static vs_arm2_cb_t s_arm2_cb = NULL;

/* 核间解析线程同步转发；订阅者应快速存值或投递消息。 */
static void on_arm2_msg(uint32_t module, uint32_t msg_id, uint32_t p2, uint32_t p3, uint32_t p4)
{
    vs_arm2_cb_t cb;
    __atomic_load(&s_arm2_cb, &cb, __ATOMIC_ACQUIRE);
    if (cb != NULL)
        cb(module, msg_id, p2, p3, p4);
}

int vs_arm2_init(void)
{
    int r = dualarm_init();
    if (r == 0)
        (void)dualarm_set_event_cb(on_arm2_msg);
    return r;
}

int vs_arm2_send(uint32_t module, uint32_t msg_id, uint32_t p2, uint32_t p3, uint32_t p4)
{
    return dualarm_send(module, msg_id, p2, p3, p4);
}

int vs_arm2_subscribe(vs_arm2_cb_t cb)
{
    __atomic_store(&s_arm2_cb, &cb, __ATOMIC_RELEASE);
    return 0;
}

int vs_arm2_get_stats(vs_arm2_stats_t *out)
{
    if (out == NULL)
        return -1;

    dualarm_stats_t s;
    if (dualarm_get_stats(&s) != 0)
        return -1;

    out->frames_ok = s.frames_ok;
    out->rx_drop = s.rx_drop;
    out->tx_drop = s.tx_drop;
    out->tx_fail = s.tx_fail;
    out->pool_empty = s.pool_empty;
    return 0;
}
#else
int vs_arm2_init(void)
{
    return -1;
}
int vs_arm2_send(uint32_t module, uint32_t msg_id, uint32_t p2, uint32_t p3, uint32_t p4)
{
    (void)module;
    (void)msg_id;
    (void)p2;
    (void)p3;
    (void)p4;
    return -1;
}
int vs_arm2_subscribe(vs_arm2_cb_t cb)
{
    (void)cb;
    return -1;
}
int vs_arm2_get_stats(vs_arm2_stats_t *out)
{
    (void)out;
    return -1;
}
#endif
