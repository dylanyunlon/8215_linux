#include "hcn_connection_services.h"
#include <bluetooth/vs_bt_backend.h>
#include <navigation/vs_navigation_backend.h>
#include <projection/vs_projection_backend.h>
#include "mw_easy_navi.h"
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
/** 平台借用字符串在此复制；VS 与页面不持有 SDK/兼容层内部指针。 */
static int copy_text(char *out, size_t capacity, const char *value)
{
    if (!value || !value[0])
        return -ENODATA;
    size_t size = strlen(value) + 1;
    if (size > capacity)
        return -ENOSPC;
    memcpy(out, value, size);
    return 0;
}
static int navigation_get(vs_navigation_t *out)
{
    const easy_navi_data_t *value = get_easy_navi_info();
    if (!value)
        return -ENODATA;
    out->nav_type = value->nav_type;
    out->light_state = value->light_state;
    out->countdown_seconds = value->countdown_seconds;
    out->distance_to_light = value->distance_to_light;
    out->icon = value->naviIcon;
    out->gps_signal = value->gps_signal;
    out->deviation = value->deviation;
    out->remaining_time_minutes = value->remaining_time_minutes;
    out->road_distance_m = value->roadRemainingDistance;
    out->destination_distance_m = value->destinationRemainingDistance;
    return 0;
}
static int navigation_name(char *out, size_t capacity)
{
#if MW_EASY_NAVI_ENABLE
    return copy_text(out, capacity, get_easy_navi_bt_name());
#else
    (void)out;
    (void)capacity;
    return -ENOTSUP;
#endif
}
extern const char *get_carlink_url(void);
static int mirror_url(char *out, size_t capacity)
{
    return copy_text(out, capacity, get_carlink_url());
}
#ifdef LVGL_BUILD_CARPLAY
#include "carplayapp_if.h"
#include "carplay_connection.h"
static int carplay_snapshot(vs_carplay_snapshot_t *out)
{
    return carplay_connection_snapshot(out);
}
static int carplay_request(void)
{
    CarplayApp *app = carplayapp_get_instance();
    if (!app)
        return -EAGAIN;
    carplayapp_request_ui(app);
    return 0;
}
#endif
#ifdef HCN_APP_HAVE_BT
#include "bt_app.h"
/** 旧 SDK 枚举仅在桥内转换；值变化必须在编译期暴露，不能静默错配。 */
typedef char bt_enum_mapping_check
    [((int)BT_APP_CALL_STATE_IDLE == (int)VS_BT_CALL_STATE_IDLE &&
      (int)BT_APP_CALL_STATE_INCOMING == (int)VS_BT_CALL_STATE_INCOMING &&
      (int)BT_APP_CALL_STATE_OUTGOING == (int)VS_BT_CALL_STATE_OUTGOING &&
      (int)BT_APP_CALL_STATE_ALERTING == (int)VS_BT_CALL_STATE_ALERTING &&
      (int)BT_APP_CALL_STATE_SPEAKING == (int)VS_BT_CALL_STATE_SPEAKING &&
      (int)BT_APP_CALL_STATE_HELD == (int)VS_BT_CALL_STATE_HELD &&
      (int)BT_APP_CALL_STATE_WAITING == (int)VS_BT_CALL_STATE_WAITING &&
      (int)BT_APP_CALL_STATE_MULTI == (int)VS_BT_CALL_STATE_MULTI &&
      (int)BT_RINGTONE_TYPE_LOCAL == (int)VS_BT_RINGTONE_TYPE_LOCAL &&
      (int)BT_RINGTONE_TYPE_INBAND == (int)VS_BT_RINGTONE_TYPE_INBAND &&
      (int)BT_CALL_ACTION_HOLD == (int)VS_BT_CALL_ACTION_HOLD &&
      (int)BT_CALL_ACTION_SWITCH == (int)VS_BT_CALL_ACTION_SWITCH &&
      (int)BT_CALL_ACTION_MERGE == (int)VS_BT_CALL_ACTION_MERGE &&
      (int)BT_CALL_ACTION_TERMINATE_AND_ACCEPT == (int)VS_BT_CALL_ACTION_TERMINATE_AND_ACCEPT &&
      (int)BT_CALL_RECORD_ALL == (int)VS_BT_CALL_RECORD_ALL &&
      (int)BT_CALL_RECORD_INCOMING == (int)VS_BT_CALL_RECORD_INCOMING &&
      (int)BT_CALL_RECORD_OUTGOING == (int)VS_BT_CALL_RECORD_OUTGOING &&
      (int)BT_CALL_RECORD_MISSED == (int)VS_BT_CALL_RECORD_MISSED &&
      (int)BT_PBAP_STATE_IDLE == (int)VS_BT_PBAP_STATE_IDLE &&
      (int)BT_PBAP_STATE_DOWNLOADING == (int)VS_BT_PBAP_STATE_DOWNLOADING &&
      (int)BT_PBAP_STATE_FINISHED == (int)VS_BT_PBAP_STATE_FINISHED &&
      (int)BT_PBAP_STATE_STOPPED == (int)VS_BT_PBAP_STATE_STOPPED &&
      (int)BT_PBAP_STATE_ERROR == (int)VS_BT_PBAP_STATE_ERROR &&
      (int)BT_PBAP_DOWNLOAD_NONE == (int)VS_BT_PBAP_DOWNLOAD_NONE &&
      (int)BT_PBAP_DOWNLOAD_PHONEBOOK == (int)VS_BT_PBAP_DOWNLOAD_PHONEBOOK &&
      (int)BT_PBAP_DOWNLOAD_CALL_RECORDS == (int)VS_BT_PBAP_DOWNLOAD_CALL_RECORDS)
         ? 1
         : -1];
static void bt_open(void *user)
{
    (void)user;
    vs_bt_backend_notify(VS_BT_EVENT_OPEN_REQUEST);
}
static void bt_home(void *user)
{
    (void)user;
    vs_bt_backend_notify(VS_BT_EVENT_HOME_REQUEST);
}
static void bt_changed(void *user)
{
    (void)user;
    vs_bt_backend_notify(VS_BT_EVENT_STATE);
}
static int bluetooth_start(const char *path)
{
    BtAppConfig config = {path};
    bt_app_init_async(path ? &config : NULL);
    return 0;
}
static void bluetooth_deinit(void)
{
    bt_app_set_ui_hooks(NULL);
    bt_app_deinit();
}
static void bluetooth_snapshot(vs_bt_snapshot_t *out)
{
    BtAppSnapshot value = {0};
    bt_app_get_snapshot(&value);
    out->power_on = value.power_on;
    out->scanning = value.scanning;
    out->phone_connected = value.phone_connected;
    out->a2dp_connected = value.a2dp_connected;
    out->avrcp_connected = value.avrcp_connected;
    out->in_call = value.in_call;
    out->auto_connect = value.auto_connect;
    out->call_audio_in_phone = value.call_audio_in_phone;
    out->ringtone_requested = value.ringtone_requested;
    out->ringtone_type_known = value.ringtone_type_known;
    out->call_state = (vs_bt_call_state_t)value.call_state;
    out->ringtone_type = (vs_bt_ringtone_type_t)value.ringtone_type;
    out->pbap_state = (vs_bt_pbap_state_t)value.pbap_state;
    out->pbap_download_type = (vs_bt_download_type_t)value.pbap_download_type;
    out->paired_count = value.paired_count;
    out->available_count = value.available_count;
    out->phonebook_count = value.phonebook_count;
    out->phonebook_filtered_count = value.phonebook_filtered_count;
    out->call_record_count = value.call_record_count;
    out->device_version = value.device_version;
    out->phonebook_version = value.phonebook_version;
    out->call_record_version = value.call_record_version;
    out->pbap_current_index = value.pbap_current_index;
    out->pbap_total_count = value.pbap_total_count;
    memcpy(out->paired_devices, value.paired_devices, sizeof(out->paired_devices));
    memcpy(out->available_devices, value.available_devices, sizeof(out->available_devices));
    memcpy(out->paired_addresses, value.paired_addresses, sizeof(out->paired_addresses));
    memcpy(out->available_addresses, value.available_addresses, sizeof(out->available_addresses));
    memcpy(out->connected_address, value.connected_address, sizeof(out->connected_address));
    memcpy(out->latest_address, value.latest_address, sizeof(out->latest_address));
    memcpy(out->active_number, value.active_number, sizeof(out->active_number));
    memcpy(out->active_contact_name, value.active_contact_name, sizeof(out->active_contact_name));
    memcpy(out->local_name, value.local_name, sizeof(out->local_name));
    memcpy(out->pairing_pin, value.pairing_pin, sizeof(out->pairing_pin));
    memcpy(out->status, value.status, sizeof(out->status));
}
static void bluetooth_hold(vs_bt_call_action_t action)
{
    bt_app_hold_call((BtCallAction)action);
}
static void bluetooth_filter(vs_bt_call_record_type_t type)
{
    bt_app_filter_call_records((BtCallRecordType)type);
}
static bool bluetooth_contact(size_t index, vs_bt_contact_t *out)
{
    BtContact value = {0};
    if (!bt_app_get_contact(index, &value))
        return false;
    memcpy(out->name, value.name, sizeof(out->name));
    memcpy(out->number, value.number, sizeof(out->number));
    return true;
}
static bool bluetooth_record(size_t index, vs_bt_call_record_type_t type, vs_bt_call_record_t *out)
{
    BtCallRecord value = {0};
    if (!bt_app_get_call_record(index, (BtCallRecordType)type, &value))
        return false;
    memcpy(out->name, value.name, sizeof(out->name));
    memcpy(out->number, value.number, sizeof(out->number));
    memcpy(out->time, value.time, sizeof(out->time));
    out->type = (vs_bt_call_record_type_t)value.type;
    return true;
}
static const vs_bt_backend_t bluetooth_backend = {
    .start = bluetooth_start,
    .is_ready = bt_app_is_ready,
    .poll = bt_app_poll,
    .deinit = bluetooth_deinit,
    .snapshot = bluetooth_snapshot,
    .set_power = bt_app_set_power,
    .start_scan = bt_app_start_scan,
    .stop_scan = bt_app_stop_scan,
    .pair_device = bt_app_pair_device,
    .remove_device = bt_app_remove_device,
    .connect_phone = bt_app_connect_phone,
    .disconnect_phone = bt_app_disconnect_phone,
    .dial = bt_app_dial,
    .redial = bt_app_redial,
    .accept_call = bt_app_accept_call,
    .hangup_call = bt_app_hangup_call,
    .hold_call = bluetooth_hold,
    .switch_call_audio = bt_app_switch_call_audio,
    .download_phonebook = bt_app_download_phonebook,
    .download_call_records = bt_app_download_call_records,
    .abort_pbap_download = bt_app_abort_pbap_download,
    .send_dtmf = bt_app_send_dtmf,
    .search_phonebook = bt_app_search_phonebook,
    .filter_call_records = bluetooth_filter,
    .set_auto_connect = bt_app_set_auto_connect,
    .set_local_name = bt_app_set_local_name,
    .set_pairing_pin = bt_app_set_pairing_pin,
    .get_contact = bluetooth_contact,
    .get_call_record = bluetooth_record,
    .name_display_copy = bt_copy_utf8_display_prefix,
};
#endif
#ifndef HCN_PROJECTION_DEFAULT_PROVIDER
#define HCN_PROJECTION_DEFAULT_PROVIDER "easyconn"
#endif
#ifndef HCN_PROJECTION_DEFAULT_MODE
#define HCN_PROJECTION_DEFAULT_MODE "demo"
#endif

/** 配置只在服务装配时读取，未知名称报错，避免误接另一套 SDK。 */
static int configure_projection(void)
{
    const char *provider = getenv("HCN_PROJECTION_PROVIDER");
    const char *mode = getenv("HCN_PROJECTION_MODE");
    if (!provider || !*provider)
        provider = HCN_PROJECTION_DEFAULT_PROVIDER;
    if (!mode || !*mode)
        mode = HCN_PROJECTION_DEFAULT_MODE;
    const char *names[] = {"easyconn", "carplay", "zhijian"};
    unsigned index;
    for (index = 0; index < VS_PROJECTION_PROVIDER_COUNT; ++index) {
        if (strcmp(provider, names[index]) == 0)
            break;
    }
    if (index == VS_PROJECTION_PROVIDER_COUNT ||
        (strcmp(mode, "demo") != 0 && strcmp(mode, "sdk") != 0)) {
        fprintf(stderr, "[projection] invalid provider=%s mode=%s\n", provider, mode);
        return -EINVAL;
    }
    int result = vs_projection_configure((vs_projection_provider_t)index,
        strcmp(mode, "demo") == 0 ? VS_PROJECTION_DEMO : VS_PROJECTION_SDK);
    fprintf(stderr, "[projection] provider=%s mode=%s result=%d\n", provider, mode, result);
    return result;
}

int hcn_connection_services_init(void)
{
    int result = configure_projection();
    if (result != 0)
        return result;
    const vs_navigation_backend_t navigation = {navigation_get, navigation_name};
    result = vs_navigation_backend_register(&navigation);
    if (result)
        return result;
    const vs_projection_backend_t projection = {
#ifdef LVGL_BUILD_CARPLAY
        .carplay_snapshot = carplay_snapshot,
        .carplay_request_ui = carplay_request,
        .carplay_connect = carplay_connection_start,
        .carplay_set_region = carplay_connection_region,
        .carplay_set_visible = carplay_connection_visible,
        .carplay_touch = carplay_connection_touch,
#endif
        .mirror_url = mirror_url,
    };
    result = vs_projection_backend_register(&projection);
    if (result) {
        vs_navigation_deinit();
        return result;
    }
#ifdef HCN_APP_HAVE_BT
    result = vs_bt_backend_register(&bluetooth_backend);
    if (result) {
        vs_projection_deinit();
        vs_navigation_deinit();
        return result;
    }
    const BtAppUiHooks hooks = {bt_open, bt_home, bt_changed, NULL};
    bt_app_set_ui_hooks(&hooks);
#endif
    return 0;
}
void hcn_connection_services_deinit(void)
{
#ifdef LVGL_BUILD_CARPLAY
    carplay_connection_shutdown();
#endif
    vs_bt_deinit();
    vs_projection_deinit();
    vs_navigation_deinit();
}
