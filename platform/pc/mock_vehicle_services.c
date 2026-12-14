/*
 * mock_vehicle_services.c（pc 后端）—— vehicle_services 门面的 PC 实现
 *
 * ui/ 只认 vehicle_services.h 这一份端口契约；两个后端各实现一份：
 *   device -> hcn_application/vehicle_services/vehicle_services.c（转发真中间件）
 *   pc     -> 本文件（转发 platform/pc/ 下的 mock 中间件，即 mock_vehicle_data.c 等）
 *
 * 这样「ui/ 调 vs_*」在两个后端上是同一条路径，换后端不会换 ABI，
 * 也不会出现「PC 上能编、device 上缺符号」这类只在一边暴露的问题。
 *
 * ⚠ 这里可以 include mock_mw_api.h（中间件替身原型），因为本文件扮演的就是中间件替身
 *   那一侧。ui/ 不允许 include 它。
 */
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include "vehicle_services.h"
#include "signal/vs_signal_internal.h"
#include "settings/vs_settings_internal.h"
#include "time/vs_datetime_internal.h"
#include "mock_mw_api.h"

static int map_veh_to_signal(veh_data_e id, vs_signal_e *out)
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

static int map_signal_to_veh(vs_signal_e id, veh_data_e *out)
{
    if (out == NULL) {
        return false;
    }
    switch (id) {
#define VS_SIGNAL_MAP(symbol, middleware)                                                          \
    case VS_SIGNAL_##symbol:                                                                       \
        *out = middleware;                                                                         \
        return true;
#include "../../../vehicle_services/signal/vs_signal_mw.def"
#undef VS_SIGNAL_MAP
    default:
        return false;
    }
}

void vs_mock_dispatch(int id, int32_t value)
{
    vs_signal_e signal;

    if (map_veh_to_signal((veh_data_e)id, &signal)) {
        vs_signal_publish(signal, value);
    }
}

/* ==================== 引导 ====================
 * pc 端的「中间件」是懒启动的 mock，无需引导；保留 vs_init/vs_deinit 是为了让
 * port/ui_backend.h 的启动路径在两个后端下形状一致。 */
bool vs_has_capability(vs_capability_e capability)
{
    switch (capability) {
    case VS_CAP_SIGNALS:
    case VS_CAP_SETTINGS:
    case VS_CAP_RADIO:
    case VS_CAP_DVR:
    case VS_CAP_BACKLIGHT:
        return true;
    default:
        return false;
    }
}

int vs_boot(void)
{
    return 0;
}

int vs_init(void)
{
    vs_signal_runtime_start();
    return 0;
}
void vs_deinit(void)
{
    vs_signal_runtime_stop();
    vs_settings_events_reset();
    vs_datetime_events_reset();
}

/* ==================== 车辆数据 ==================== */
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
    return -ENOTSUP;
}

int vs_backend_signal_read(vs_signal_e id, int32_t *out)
{
    veh_data_e veh_id;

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

/* ==================== 用户参数 / 背光 / 版本 / 按键 / 设备状态 ==================== */
bool vs_usr_param_ready(void)
{
    return get_recovery_usr_param();
}

/** 公共设置键只在后端翻译为中间件 ID，避免 void * 类型泄漏到应用。 */
static const usr_param_handle_e s_setting_ids[VS_SETTING_COUNT] = {
    USR_PARAM_LANGUAGE, USR_PARAM_MILE_FORMAT, USR_PARAM_BRIGHTNESS_LEVEL, USR_PARAM_THEME,
    USR_PARAM_BT_SWITCH};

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

static int mock_brightness = 60;
static int mock_manual_brightness = 60;
static bool mock_auto_brightness;

int vs_brightness_set_percent(int percent)
{
    if (percent < 0 || percent > 100)
        return -1;
    mock_brightness = mock_manual_brightness = percent;
    mock_auto_brightness = false;
    return 0;
}

int vs_brightness_get(int *percent, bool *auto_enabled)
{
    if (!percent || !auto_enabled)
        return -1;
    *percent = mock_brightness;
    *auto_enabled = mock_auto_brightness;
    return 0;
}

int vs_brightness_set_auto(bool enabled)
{
    if (enabled != mock_auto_brightness) {
        if (enabled)
            mock_manual_brightness = mock_brightness;
        mock_brightness = enabled ? 40 : mock_manual_brightness;
        mock_auto_brightness = enabled;
    }
    return 0;
}

void vs_backlight_set(int level)
{
    set_backlight_level((uint8_t)level);
}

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

/* ==================== 收音机（转发中间件替身 mock_radio_mw.c） ====================
 * 与 device 侧 vehicle_services.c 的 vs_radio_* 同构：门面只做转发 + 类型翻译。
 * 这里把 vs_radio_info_t 逐字段拷成中间件的 radio_info_t —— 逐字段赋值本身就是编译期
 * 校验（成员名/类型对不上直接报错）；两边与真中间件的取值一致性由 device 侧
 * vehicle_services.c 里的 _Static_assert 保证（MSVC 的 C 模式不认 _Static_assert）。 */

int vs_radio_init(int region)
{
    return radio_init(region);
}
void vs_radio_deinit(void)
{
    radio_deinit();
}

void vs_radio_get_info(vs_radio_info_t *out)
{
    radio_info_t tmp;

    if (out == NULL)
        return;
    radio_get_info(&tmp);
    out->freq = tmp.freq;
    out->scan_type = tmp.scan_type;
    out->stereo = tmp.stereo;
    out->local = tmp.local;
    out->mute = tmp.mute;
    out->level = tmp.level;
    out->region = tmp.region;
    out->band = tmp.band;
    out->indexof = tmp.indexof;
    memcpy(out->ps, tmp.ps, sizeof(out->ps));
    memcpy(out->rt, tmp.rt, sizeof(out->rt));
    out->pty = tmp.pty;
    out->rds_state = tmp.rds_state;
}

int vs_radio_get_band(void)
{
    return radio_get_band();
}
bool vs_radio_is_scanning(void)
{
    return radio_is_scanning();
}
int vs_radio_set_mute(bool mute)
{
    return radio_set_mute(mute);
}
int vs_radio_set_local(bool local)
{
    return radio_set_local(local);
}
int vs_radio_prev(void)
{
    return radio_prev();
}
int vs_radio_next(void)
{
    return radio_next();
}
int vs_radio_step_up(void)
{
    return radio_step_up();
}
int vs_radio_step_down(void)
{
    return radio_step_down();
}
int vs_radio_scan(int type)
{
    return radio_scan(type);
}
int vs_radio_scan_as(int count)
{
    return radio_scan_as(count);
}
int vs_radio_scan_stop(void)
{
    return radio_scan_stop();
}
void vs_radio_preset_play(int seconds)
{
    radio_preset_play(seconds);
}
void vs_radio_preset_stop(void)
{
    radio_preset_stop();
}
int vs_radio_set_band_restore(int band)
{
    return radio_set_band_restore((radio_band_t)band);
}

int vs_radio_get_preset(int band, int *out, int max)
{
    return radio_get_preset((radio_band_t)band, out, max);
}

int vs_radio_set_preset(int band, const int *freqs, int count)
{
    return radio_set_preset((radio_band_t)band, freqs, count);
}

void vs_radio_set_uiband_freq(int band, int index, int freq_khz)
{
    radio_set_uiband_freq((radio_band_t)band, index, freq_khz);
}

/* ==================== DVR（转发中间件替身 mock_dvr_mw.c） ====================
 * 与 device 侧 vehicle_services.c 的 vs_dvr_* 同构：门面只做转发 + 类型翻译。
 * 这里把 dvr_status_t / dvr_file_t 逐字段拷成 vs_dvr_* —— 逐字段赋值本身就是编译期
 * 校验（成员名/类型对不上直接报错）；两边与真中间件的取值一致性由 device 侧
 * vehicle_services.c 里的 _Static_assert 保证（MSVC 的 C 模式不认 _Static_assert）。
 * pc 替身没有硬件：dvr_init 造一份假状态与假文件列表，预览由 dvr_get_preview_rgba
 * 合成一张会动的画面，让 UI 的"取像素自己贴"(SW) 这条路径在模拟器上也能跑通。 */

int vs_dvr_detect(void)
{
    return dvr_detect();
}
bool vs_dvr_is_active(void)
{
    return dvr_is_active() != 0;
}
int vs_dvr_init(void)
{
    return dvr_init();
}
void vs_dvr_deinit(void)
{
    dvr_deinit();
}

int vs_dvr_set_preview(int x, int y, int w, int h, int fmt)
{
    return dvr_set_preview(x, y, w, h, (dvr_fmt_t)fmt);
}

int vs_dvr_start(void)
{
    return dvr_start();
}
int vs_dvr_stop(void)
{
    return dvr_stop();
}
int vs_dvr_set_preview_visible(int on)
{
    return dvr_set_preview_visible(on);
}

int vs_dvr_get_preview_rgba(uint8_t *dst, uint32_t stride, uint32_t w, uint32_t h)
{
    return dvr_get_preview_rgba(dst, stride, w, h);
}

uint32_t vs_dvr_get_frame_seq(void)
{
    return dvr_get_frame_seq();
}

int vs_dvr_snapshot(const char *path)
{
    return dvr_snapshot(path);
}
int vs_dvr_record_start(const char *path)
{
    return dvr_record_start(path);
}
int vs_dvr_record_stop(void)
{
    return dvr_record_stop();
}

int vs_dvr_view_switch(int mode)
{
    return dvr_view_switch(mode);
}
int vs_dvr_get_view_mode(void)
{
    return dvr_get_view_mode();
}

int vs_dvr_req_id(void)
{
    return dvr_req_id();
}
int vs_dvr_get_id(char *out, uint32_t size)
{
    return dvr_get_id(out, size);
}
int vs_dvr_req_status(void)
{
    return dvr_req_status();
}

void vs_dvr_get_status(vs_dvr_status_t *out)
{
    dvr_status_t tmp;
    int i;

    if (out == NULL)
        return;
    dvr_get_status(&tmp);
    out->online = tmp.online;
    out->running = tmp.running;
    out->view_mode = tmp.view_mode;
    out->sd = tmp.sd;
    out->rec = tmp.rec;
    out->lock = tmp.lock;
    out->sd_full = tmp.sd_full;
    out->sd_err = tmp.sd_err;
    out->mic = tmp.mic;
    out->list_ready = tmp.list_ready;
    for (i = 0; i < VS_DVR_MODE_NUM; i++) {
        out->file_count[i] = tmp.file_count[i];
    }
    out->frame_seq = tmp.frame_seq;
    out->decode_ok = tmp.decode_ok;
    out->decode_fail = tmp.decode_fail;
    out->bad_frames = tmp.bad_frames;
    memcpy(out->version, tmp.version, sizeof(out->version));
    out->loop_min = tmp.loop_min;
}

int vs_dvr_get_list(int mode)
{
    return dvr_get_list(mode);
}
bool vs_dvr_is_filelist_ready(void)
{
    return dvr_is_filelist_ready() != 0;
}
void vs_dvr_clear_skip_jpeg(void)
{
    dvr_clear_skip_jpeg();
}

int vs_dvr_get_file_count(int mode)
{
    return dvr_get_file_count(mode);
}

int vs_dvr_get_file(int mode, uint16_t index, vs_dvr_file_t *out)
{
    dvr_file_t tmp;
    int r;

    if (out == NULL)
        return -1;
    r = dvr_get_file(mode, index, &tmp);
    if (r != 0)
        return r;
    memcpy(out->name, tmp.name, sizeof(out->name));
    out->file_no = tmp.file_no;
    out->year = tmp.year;
    out->mon = tmp.mon;
    out->day = tmp.day;
    out->hour = tmp.hour;
    out->min = tmp.min;
    out->sec = tmp.sec;
    out->locked = tmp.locked;
    return 0;
}

int vs_dvr_pb_start(int mode, uint16_t index)
{
    return dvr_pb_start(mode, index);
}
int vs_dvr_pb_pause(void)
{
    return dvr_pb_pause();
}
int vs_dvr_pb_stop(void)
{
    return dvr_pb_stop();
}
int vs_dvr_pb_ff(void)
{
    return dvr_pb_ff();
}
int vs_dvr_pb_fb(void)
{
    return dvr_pb_fb();
}

int vs_dvr_set_loop_time(uint8_t min)
{
    return dvr_set_loop_time(min);
}
int vs_dvr_format(void)
{
    return dvr_format();
}
int vs_dvr_restore_default(void)
{
    return dvr_restore_default();
}
int vs_dvr_set_mic(uint8_t onoff)
{
    return dvr_set_mic(onoff);
}
int vs_dvr_set_stamp(uint8_t onoff)
{
    return dvr_set_stamp(onoff);
}
int vs_dvr_del_file(int mode, uint16_t index)
{
    return dvr_del_file(mode, index);
}
int vs_dvr_set_time(const struct tm *t)
{
    return dvr_set_time(t);
}

int vs_dvr_get_tf_capacity(uint32_t *used_mb, uint32_t *total_mb)
{
    return dvr_get_tf_capacity(used_mb, total_mb);
}
