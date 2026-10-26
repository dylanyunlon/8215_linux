#include <stddef.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>

#include "vehicle_services.h"
#include "tests/vehicle_services_mock.h"

#include <mw/vehicle_param.h>
#include <mw/mw_init.h>
#include <mw/msg_manage.h>
#include <mw/set_param.h>
#include <mw/usr_backlight.h>
#include <mw/usr_utils.h>
#include <mw/key_common.h>
#include <mw/dev_state.h>
#include <mw/radio_mw.h>
#include <mw/dvr_mw.h>

static bool s_mw_inited = false;
static vs_change_cb_t s_veh_cb = NULL;

#if MW_MSG_MANAGE_ENABLE
static void on_msg_media(msg_manage_media_event_e event,
                         const msg_manage_media_info_t* info);
#endif

/* Map middleware signal IDs to the facade's stable UI-facing IDs. */
static bool map_veh_signal(veh_data_e id, vs_signal_e* out) {
    if (out == NULL) return false;
    switch (id) {
    case VEH_SPEED_CURRENT:       *out = VS_SIGNAL_SPEED;   return true;
    case VEH_SPEED_ENGINE:        *out = VS_SIGNAL_RPM;     return true;
    case VEH_GEAR_POSITION:       *out = VS_SIGNAL_GEAR;    return true;
    case VEH_TRAM_POWR:           *out = VS_SIGNAL_POWER;   return true;
    case VEH_TRAM_REMAIN_BATTARY: *out = VS_SIGNAL_BATTERY; return true;
    default:                      return false;
    }
}

static void emit_signal(vs_signal_e signal, int32_t value) {
    vs_change_cb_t cb;
    __atomic_load(&s_veh_cb, &cb, __ATOMIC_ACQUIRE);
    if (cb != NULL) cb(signal, value);
}

/* Runs on the middleware writer thread: forward only, never block. */
static void on_vehicle_change(veh_data_e id, int32_t value) {
    vs_signal_e signal;
    if (!map_veh_signal(id, &signal)) return;
    emit_signal(signal, value);
}

int vs_subscribe(vs_change_cb_t cb) {
    __atomic_store(&s_veh_cb, &cb, __ATOMIC_RELEASE);
    return 0;
}

void vs_unsubscribe(void) {
    vs_change_cb_t cb = NULL;
    __atomic_store(&s_veh_cb, &cb, __ATOMIC_RELEASE);
}

int vs_init(void) {
    if (!s_mw_inited) {
        if (mw_init() != 0) {
            return -1;
        }
        s_mw_inited = true;
    }

    /* Mock mode owns the five vehicle signals; keep the real callback out so
     * the two sources cannot interleave. Other middleware services stay up. */
    if (vs_mock_start(emit_signal)) {
        vehicle_param_set_change_cb(NULL);
    } else {
        vehicle_param_set_change_cb(on_vehicle_change);
    }
#if MW_MSG_MANAGE_ENABLE
    msg_manage_set_cb(on_msg_media);
#endif
    printf("vehicle services init success!\n");
    return 0;
}

void vs_deinit(void) {
    vs_mock_stop();
    vs_unsubscribe();
    vehicle_param_set_change_cb(NULL);
#if MW_MSG_MANAGE_ENABLE
    msg_manage_remove_cb(on_msg_media);
#endif
}

int32_t vs_get(int id) {
    vs_signal_e signal;
    int32_t mock_value;

    if (map_veh_signal((veh_data_e)id, &signal) &&
        vs_mock_get(signal, &mock_value)) {
        return mock_value;
    }
    return vehicle_get_data((veh_data_e)id);
}

static bool map_signal_to_veh(vs_signal_e id, veh_data_e* out) {
    if (out == NULL) return false;
    switch (id) {
    case VS_SIGNAL_SPEED:   *out = VEH_SPEED_CURRENT;       return true;
    case VS_SIGNAL_RPM:     *out = VEH_SPEED_ENGINE;        return true;
    case VS_SIGNAL_GEAR:    *out = VEH_GEAR_POSITION;       return true;
    case VS_SIGNAL_POWER:   *out = VEH_TRAM_POWR;           return true;
    case VS_SIGNAL_BATTERY: *out = VEH_TRAM_REMAIN_BATTARY; return true;
    default:                return false;
    }
}

int32_t vs_signal_get(vs_signal_e id) {
    veh_data_e veh_id;
    int32_t mock_value;

    if (vs_mock_get(id, &mock_value)) return mock_value;
    if (!map_signal_to_veh(id, &veh_id)) return 0;
    return vehicle_get_data(veh_id);
}

void vs_set(int id, int32_t value) {
    vehicle_set_data((veh_data_e)id, value);
}

#if MW_MSG_MANAGE_ENABLE
static void on_msg_media(msg_manage_media_event_e event,
                         const msg_manage_media_info_t* info) {
    printf("[vs] storage %s %s: %s -> %s (%s)\n",
           info->media_type == MW_MSG_MEDIA_SD ? "SD" :
           info->media_type == MW_MSG_MEDIA_USB ? "USB" : "UNKNOWN",
           event == MW_MSG_MEDIA_MOUNTED ? " mounted" : " unmounted",
           info->device, info->mount_point, info->fs_type);
}

int vs_storage_get_mounts(vs_storage_info_t* out, int cap) {
    if (out == NULL || cap <= 0) return -1;

    msg_manage_media_info_t tmp[MW_MSG_MAX_DEVS];
    int want = (cap > MW_MSG_MAX_DEVS) ? MW_MSG_MAX_DEVS : cap;
    int n = msg_manage_get_mounts(tmp, want);
    if (n < 0) return -1;

    for (int i = 0; i < n; i++) {
        vs_storage_info_t* e = &out[i];
        memset(e, 0, sizeof(*e));
        strncpy(e->device, tmp[i].device, sizeof(e->device) - 1);
        strncpy(e->mount_point, tmp[i].mount_point, sizeof(e->mount_point) - 1);
        strncpy(e->fs_type, tmp[i].fs_type, sizeof(e->fs_type) - 1);
        e->media_type = (int)tmp[i].media_type;
    }
    return n;
}
#else
int vs_storage_get_mounts(vs_storage_info_t* out, int cap) {
    (void)out;
    (void)cap;
    return -1;
}
#endif

bool vs_usr_param_ready(void) {
    return get_recovery_usr_param();
}

bool vs_usr_param_get(int id, void* param) {
    return get_usr_param((usr_param_handle_e)id, param);
}

bool vs_usr_param_set(int id, void* param) {
    return set_usr_param((usr_param_handle_e)id, param);
}

#ifndef MW_BL_PWM_ENABLE
#define MW_BL_PWM_ENABLE 0
#endif

#if MW_BL_PWM_ENABLE
void vs_backlight_set(int level) {
    set_backlight_level((uint8_t)level);
}
#else
void vs_backlight_set(int level) {
    (void)level;
}
#endif

const char* vs_soc_version(void) {
    return get_soc_version();
}

int vs_key_cb_set(vs_key_cb_t cb) {
    return set_key_event_cb(cb);
}

void vs_boot_anim_set(int state) {
    set_boot_animation_status((animation_state_e)state);
}

int vs_boot_anim_get(void) {
    return (int)get_boot_animation_status();
}

void vs_check_self_set(int state) {
    set_check_self_state((check_self_state_e)state);
}

int vs_check_self_get(void) {
    return (int)get_check_self_state();
}

/* BT is provided by application/adapters/bt. These compatibility entry points
 * keep the original facade signature until all callers are migrated. */
int vs_bt_init(void) { return VS_BT_ERR_NOTINIT; }
int vs_bt_scan_start(int duration_ms) { (void)duration_ms; return VS_BT_ERR_NOTINIT; }
int vs_bt_scan_wait(int timeout_ms) { (void)timeout_ms; return VS_BT_ERR_NOTINIT; }
int vs_bt_scan_cancel(void) { return VS_BT_ERR_NOTINIT; }
int vs_bt_reconnect_start(const char *addr) { (void)addr; return VS_BT_ERR_NOTINIT; }
int vs_bt_reconnect_stop(void) { return VS_BT_ERR_NOTINIT; }
int vs_bt_selftest(void) { return VS_BT_ERR_NOTINIT; }

int vs_radio_init(int region) {
    return radio_init(region);
}

void vs_radio_deinit(void) {
    radio_deinit();
}

void vs_radio_get_info(vs_radio_info_t* out) {
    if (out == NULL) return;

    radio_info_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    radio_get_info(&tmp);

    out->freq      = tmp.freq;
    out->scan_type = tmp.scan_type;
    out->stereo    = tmp.stereo;
    out->local     = tmp.local;
    out->mute      = tmp.mute;
    out->level     = tmp.level;
    out->region    = tmp.region;
    out->band      = tmp.band;
    out->indexof   = tmp.indexof;
    memcpy(out->ps, tmp.ps, sizeof(out->ps));
    memcpy(out->rt, tmp.rt, sizeof(out->rt));
    out->pty       = tmp.pty;
    out->rds_state = tmp.rds_state;
}

int vs_radio_get_band(void) {
    return radio_get_band();
}

int vs_radio_get_preset(int band, int* out, int max) {
    return radio_get_preset((radio_band_t)band, out, max);
}

bool vs_radio_is_scanning(void) {
    return radio_is_scanning();
}

int vs_radio_set_mute(bool mute) {
    return radio_set_mute(mute);
}

int vs_radio_set_local(bool local) {
    return radio_set_local(local);
}

int vs_radio_prev(void) { return radio_prev(); }
int vs_radio_next(void) { return radio_next(); }
int vs_radio_step_up(void) { return radio_step_up(); }
int vs_radio_step_down(void) { return radio_step_down(); }

int vs_radio_scan(int type) {
    return radio_scan(type);
}

int vs_radio_scan_as(int count) {
    return radio_scan_as(count);
}

int vs_radio_scan_stop(void) {
    return radio_scan_stop();
}

void vs_radio_preset_play(int seconds) {
    radio_preset_play(seconds);
}

void vs_radio_preset_stop(void) {
    radio_preset_stop();
}

void vs_radio_set_uiband_freq(int band, int index, int freq_khz) {
    radio_set_uiband_freq((radio_band_t)band, index, freq_khz);
}

int vs_radio_set_band_restore(int band) {
    return radio_set_band_restore((radio_band_t)band);
}

int vs_dvr_detect(void) { return dvr_detect(); }
bool vs_dvr_is_active(void) { return dvr_is_active() != 0; }
int vs_dvr_init(void) { return dvr_init(); }
void vs_dvr_deinit(void) { dvr_deinit(); }

int vs_dvr_set_preview(int x, int y, int w, int h, int fmt) {
    return dvr_set_preview(x, y, w, h, (dvr_fmt_t)fmt);
}

int vs_dvr_start(void) { return dvr_start(); }
int vs_dvr_stop(void) { return dvr_stop(); }
int vs_dvr_set_preview_visible(int on) { return dvr_set_preview_visible(on); }

int vs_dvr_get_preview_rgba(uint8_t* dst, uint32_t stride, uint32_t w, uint32_t h) {
    return dvr_get_preview_rgba(dst, stride, w, h);
}

uint32_t vs_dvr_get_frame_seq(void) { return dvr_get_frame_seq(); }

int vs_dvr_snapshot(const char* path) { return dvr_snapshot(path); }
int vs_dvr_record_start(const char* path) { return dvr_record_start(path); }
int vs_dvr_record_stop(void) { return dvr_record_stop(); }

int vs_dvr_view_switch(int mode) { return dvr_view_switch(mode); }
int vs_dvr_get_view_mode(void) { return dvr_get_view_mode(); }

int vs_dvr_req_id(void) { return dvr_req_id(); }
int vs_dvr_get_id(char* out, uint32_t size) { return dvr_get_id(out, size); }
int vs_dvr_req_status(void) { return dvr_req_status(); }

void vs_dvr_get_status(vs_dvr_status_t* out) {
    if (out == NULL) return;

    dvr_status_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    dvr_get_status(&tmp);

    out->online      = tmp.online;
    out->running     = tmp.running;
    out->view_mode   = tmp.view_mode;
    out->sd          = tmp.sd;
    out->rec         = tmp.rec;
    out->lock        = tmp.lock;
    out->sd_full     = tmp.sd_full;
    out->sd_err      = tmp.sd_err;
    out->mic         = tmp.mic;
    out->list_ready  = tmp.list_ready;
    for (int i = 0; i < VS_DVR_MODE_NUM; i++) {
        out->file_count[i] = tmp.file_count[i];
    }
    out->frame_seq   = tmp.frame_seq;
    out->decode_ok   = tmp.decode_ok;
    out->decode_fail = tmp.decode_fail;
    out->bad_frames  = tmp.bad_frames;
    memcpy(out->version, tmp.version, sizeof(out->version));
    out->loop_min    = tmp.loop_min;
}

int vs_dvr_get_list(int mode) { return dvr_get_list(mode); }
bool vs_dvr_is_filelist_ready(void) { return dvr_is_filelist_ready() != 0; }
void vs_dvr_clear_skip_jpeg(void) { dvr_clear_skip_jpeg(); }

int vs_dvr_get_file_count(int mode) { return dvr_get_file_count(mode); }

int vs_dvr_get_file(int mode, uint16_t index, vs_dvr_file_t* out) {
    if (out == NULL) return -1;

    dvr_file_t tmp;
    int r = dvr_get_file(mode, index, &tmp);
    if (r != 0) return r;

    memcpy(out->name, tmp.name, sizeof(out->name));
    out->file_no = tmp.file_no;
    out->year    = tmp.year;
    out->mon     = tmp.mon;
    out->day     = tmp.day;
    out->hour    = tmp.hour;
    out->min     = tmp.min;
    out->sec     = tmp.sec;
    out->locked  = tmp.locked;
    return 0;
}

int vs_dvr_pb_start(int mode, uint16_t index) { return dvr_pb_start(mode, index); }
int vs_dvr_pb_pause(void) { return dvr_pb_pause(); }
int vs_dvr_pb_stop(void) { return dvr_pb_stop(); }
int vs_dvr_pb_ff(void) { return dvr_pb_ff(); }
int vs_dvr_pb_fb(void) { return dvr_pb_fb(); }

int vs_dvr_set_loop_time(uint8_t min) { return dvr_set_loop_time(min); }
int vs_dvr_format(void) { return dvr_format(); }
int vs_dvr_restore_default(void) { return dvr_restore_default(); }
int vs_dvr_set_mic(uint8_t onoff) { return dvr_set_mic(onoff); }
int vs_dvr_set_stamp(uint8_t onoff) { return dvr_set_stamp(onoff); }
int vs_dvr_del_file(int mode, uint16_t index) { return dvr_del_file(mode, index); }
int vs_dvr_set_time(const struct tm* t) { return dvr_set_time(t); }

int vs_dvr_get_tf_capacity(uint32_t* used_mb, uint32_t* total_mb) {
    return dvr_get_tf_capacity(used_mb, total_mb);
}

#if MW_ARM2_COM_ENABLE
#include <mw/dualarm.h>

static vs_arm2_cb_t s_arm2_cb = NULL;

static void on_arm2_msg(uint32_t module, uint32_t msg_id,
                        uint32_t p2, uint32_t p3, uint32_t p4) {
    vs_arm2_cb_t cb;
    __atomic_load(&s_arm2_cb, &cb, __ATOMIC_ACQUIRE);
    if (cb != NULL) cb(module, msg_id, p2, p3, p4);
}

int vs_arm2_init(void) {
    int r = dualarm_init();
    if (r == 0) (void)dualarm_set_event_cb(on_arm2_msg);
    return r;
}

int vs_arm2_send(uint32_t module, uint32_t msg_id,
                 uint32_t p2, uint32_t p3, uint32_t p4) {
    return dualarm_send(module, msg_id, p2, p3, p4);
}

int vs_arm2_subscribe(vs_arm2_cb_t cb) {
    __atomic_store(&s_arm2_cb, &cb, __ATOMIC_RELEASE);
    return 0;
}

int vs_arm2_get_stats(vs_arm2_stats_t* out) {
    if (out == NULL) return -1;

    dualarm_stats_t s;
    if (dualarm_get_stats(&s) != 0) return -1;

    out->frames_ok  = s.frames_ok;
    out->rx_drop    = s.rx_drop;
    out->tx_drop    = s.tx_drop;
    out->tx_fail    = s.tx_fail;
    out->pool_empty = s.pool_empty;
    return 0;
}
#else
int vs_arm2_init(void) { return -1; }
int vs_arm2_send(uint32_t module, uint32_t msg_id,
                 uint32_t p2, uint32_t p3, uint32_t p4) {
    (void)module; (void)msg_id; (void)p2; (void)p3; (void)p4;
    return -1;
}
int vs_arm2_subscribe(vs_arm2_cb_t cb) { (void)cb; return -1; }
int vs_arm2_get_stats(vs_arm2_stats_t* out) { (void)out; return -1; }
#endif
