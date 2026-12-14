#include "../bluetooth/vs_bt_backend.h"
#include "../navigation/vs_navigation_backend.h"
#include "../projection/vs_projection_backend.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
/** 纯消费线程夹具：明确区分请求提交与异步就绪，无硬件/SDK 依赖。 */
static bool ready;
static int commands, starts, stopped, notifications, handle_other;
static unsigned notified;
static vs_bt_snapshot_t state;
static vs_carplay_snapshot_t carplay;
static int request_count;
static int start(const char *path)
{
    assert(path == NULL || strcmp(path, "test.cfg") == 0);
    ++starts;
    return 0;
}
static bool is_ready(void)
{
    return ready;
}
static void poll(void)
{
}
static void deinit(void)
{
    ++stopped;
    ready = false;
}
static void snapshot(vs_bt_snapshot_t *out)
{
    *out = state;
}
static void command(void)
{
    ++commands;
}
static void flag(bool value)
{
    (void)value;
    ++commands;
}
static void text(const char *value)
{
    assert(value);
    ++commands;
}
static void action(vs_bt_call_action_t value)
{
    (void)value;
    ++commands;
}
static void filter(vs_bt_call_record_type_t value)
{
    (void)value;
    ++commands;
}
static bool contact(size_t index, vs_bt_contact_t *out)
{
    strcpy(out->name, "temporary");
    if (index)
        return false;
    strcpy(out->number, "123");
    return true;
}
static bool record(size_t index, vs_bt_call_record_type_t type, vs_bt_call_record_t *out)
{
    (void)type;
    strcpy(out->name, "record");
    return index == 0;
}
static bool name_copy(char *out, size_t capacity, const char *value)
{
    size_t size = strlen(value) + 1;
    if (size > capacity)
        return false;
    memcpy(out, value, size);
    return true;
}
static const vs_bt_backend_t bluetooth = {
    .start = start,
    .is_ready = is_ready,
    .poll = poll,
    .deinit = deinit,
    .snapshot = snapshot,
    .set_power = flag,
    .start_scan = command,
    .stop_scan = command,
    .pair_device = text,
    .remove_device = text,
    .connect_phone = text,
    .disconnect_phone = text,
    .dial = text,
    .redial = command,
    .accept_call = command,
    .hangup_call = command,
    .hold_call = action,
    .switch_call_audio = flag,
    .download_phonebook = command,
    .download_call_records = command,
    .abort_pbap_download = command,
    .send_dtmf = text,
    .search_phonebook = text,
    .filter_call_records = filter,
    .set_auto_connect = flag,
    .set_local_name = text,
    .set_pairing_pin = text,
    .get_contact = contact,
    .get_call_record = record,
    .name_display_copy = name_copy,
};
static void observer(unsigned events, void *user)
{
    (void)user;
    notified |= events;
    ++notifications;
    vs_bt_poll();
    if (handle_other)
        vs_bt_unsubscribe(handle_other);
}
static void removed_observer(unsigned events, void *user)
{
    (void)events;
    (void)user;
    assert(!"unsubscribed callback ran");
}
static int navigation(vs_navigation_t *out)
{
    out->road_distance_m = 123;
    return 0;
}
static int device_name(char *out, size_t capacity)
{
    if (capacity < 5)
        return -ENOSPC;
    strcpy(out, "navi");
    return 0;
}
static int carplay_get(vs_carplay_snapshot_t *out)
{
    *out = carplay;
    return 0;
}
static int request(void)
{
    ++request_count;
    return 0;
}
static int url(char *out, size_t capacity)
{
    if (capacity < 12)
        return -ENOSPC;
    strcpy(out, "ec://device");
    return 0;
}
static void test_bluetooth(void)
{
    vs_bt_snapshot_t out;
    memset(&out, 0x55, sizeof(out));
    vs_bt_snapshot_t unchanged = out;
    assert(vs_bt_get_snapshot(&out) == -ENODEV);
    assert(memcmp(&out, &unchanged, sizeof(out)) == 0);
    assert(vs_bt_start(NULL) == -ENODEV);
    assert(vs_bt_set_power(true) == -ENODEV);
    assert(vs_bt_backend_register(NULL) == -EINVAL);
    vs_bt_backend_t invalid = bluetooth;
    invalid.accept_call = NULL;
    assert(vs_bt_backend_register(&invalid) == -EINVAL);
    assert(vs_bt_backend_register(&bluetooth) == 0);
    assert(vs_bt_backend_register(&bluetooth) == -EALREADY);
    assert(vs_bt_start("test.cfg") == 0 && starts == 1);
    assert(!vs_bt_is_ready());
    assert(vs_bt_set_power(true) == -EAGAIN);
    assert(vs_bt_get_snapshot(&out) == -EAGAIN);
    assert(memcmp(&out, &unchanged, sizeof(out)) == 0);
    ready = true;
    state.phone_connected = true;
    state.paired_count = 999;
    assert(vs_bt_get_snapshot(&out) == 0 && out.phone_connected &&
           out.paired_count == VS_BT_DEVICE_MAX);
    assert(vs_bt_get_snapshot(NULL) == -EINVAL);
    assert(vs_bt_pair_device(NULL) == -EINVAL);
    assert(vs_bt_connect_phone("") == -EINVAL);
    assert(vs_bt_dial("") == -EINVAL);
    assert(vs_bt_hold_call((vs_bt_call_action_t)99) == -EINVAL);
    assert(vs_bt_filter_call_records((vs_bt_call_record_type_t)-1) == -EINVAL);
    assert(commands == 0);
    assert(vs_bt_set_power(true) == 0);
    assert(vs_bt_pair_device("01:02:03:04:05:06") == 0);
    assert(vs_bt_accept_call() == 0);
    assert(vs_bt_hangup_call() == 0);
    assert(vs_bt_search_phonebook("") == 0);
    assert(commands == 5);
    vs_bt_contact_t person;
    memset(&person, 0x66, sizeof(person));
    vs_bt_contact_t saved = person;
    assert(!vs_bt_get_contact(1, &person));
    assert(!memcmp(&person, &saved, sizeof(person)));
    assert(vs_bt_get_contact(0, &person) && !strcmp(person.number, "123"));
    vs_bt_call_record_t call;
    memset(&call, 0x77, sizeof(call));
    vs_bt_call_record_t before = call;
    assert(!vs_bt_get_call_record(1, VS_BT_CALL_RECORD_ALL, &call));
    assert(!memcmp(&call, &before, sizeof(call)));
    int first = vs_bt_subscribe(observer, NULL);
    assert(first > 0);
    handle_other = vs_bt_subscribe(removed_observer, NULL);
    assert(handle_other > 0);
    vs_bt_backend_notify(VS_BT_EVENT_OPEN_REQUEST);
    vs_bt_poll();
    assert(notifications == 1 && notified == (VS_BT_EVENT_STATE | VS_BT_EVENT_OPEN_REQUEST));
    vs_bt_poll();
    assert(notifications == 1);
    state.call_state = VS_BT_CALL_STATE_INCOMING;
    vs_bt_poll();
    assert(notifications == 2);
    ready = false;
    vs_bt_poll();
    assert(notifications == 3);
    vs_bt_unsubscribe(first);
    vs_bt_backend_notify(VS_BT_EVENT_HOME_REQUEST);
    vs_bt_poll();
    assert(notifications == 3);
    vs_bt_deinit();
    assert(stopped == 1);
    assert(vs_bt_backend_register(&bluetooth) == 0);
    int second = vs_bt_subscribe(observer, NULL);
    assert(second > first);
    vs_bt_unsubscribe(first);
    ready = true;
    vs_bt_poll();
    assert(notifications == 4);
    int handles[7];
    for (size_t index = 0; index < 7; ++index) {
        handles[index] = vs_bt_subscribe(observer, NULL);
        assert(handles[index] > 0);
    }
    assert(vs_bt_subscribe(observer, NULL) == -ENOSPC);
    assert(vs_bt_subscribe(NULL, NULL) == -EINVAL);
    vs_bt_deinit();
    assert(stopped == 2);
}
static void test_navigation_projection(void)
{
    vs_navigation_t out = {.road_distance_m = 55};
    assert(vs_navigation_get(NULL) == -EINVAL);
    assert(vs_navigation_get(&out) == -ENODEV && out.road_distance_m == 55);
    const vs_navigation_backend_t nav = {navigation, device_name};
    assert(vs_navigation_backend_register(&nav) == 0);
    assert(vs_navigation_backend_register(&nav) == -EALREADY);
    assert(vs_navigation_get(&out) == 0 && out.road_distance_m == 123);
    char text_out[32] = "keep";
    assert(vs_navigation_device_name(text_out, 2) == -ENOSPC && !strcmp(text_out, "keep"));
    assert(vs_navigation_device_name(text_out, sizeof(text_out)) == 0 && !strcmp(text_out, "navi"));
    vs_carplay_snapshot_t cp = {.connected = true};
    assert(vs_carplay_get_snapshot(&cp) == -ENODEV && cp.connected);
    assert(vs_mirror_video_set(true) == -ENOTSUP);
    vs_projection_backend_t projection = {.carplay_snapshot = carplay_get};
    assert(vs_projection_backend_register(&projection) == -EINVAL);
    projection.carplay_request_ui = request;
    projection.mirror_url = url;
    assert(vs_projection_backend_register(&projection) == 0);
    assert(vs_projection_backend_register(&projection) == -EALREADY);
    assert(vs_carplay_request_ui() == -ENOTCONN && request_count == 0);
    carplay.connected = true;
    assert(vs_carplay_request_ui() == -EACCES && request_count == 0);
    carplay.display_allowed = true;
    assert(vs_carplay_request_ui() == 0 && request_count == 1);
    strcpy(text_out, "keep");
    assert(vs_mirror_url_get(text_out, 3) == -ENOSPC && !strcmp(text_out, "keep"));
    assert(vs_mirror_url_get(text_out, sizeof(text_out)) == 0 && !strcmp(text_out, "ec://device"));
    assert(vs_mirror_video_set(true) == -ENOTSUP);
    vs_projection_deinit();
    vs_navigation_deinit();
    assert(vs_navigation_get(&out) == -ENODEV);
    assert(vs_carplay_request_ui() == -ENODEV);
}
int main(void)
{
    test_bluetooth();
    test_navigation_projection();
    puts("VS connection contract PASS");
    return 0;
}
