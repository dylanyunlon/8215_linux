#include "vs_bt_backend.h"
#include "../events/vs_events.h"
#include <errno.h>
#include <limits.h>
#include <string.h>
/** 消费线程独占的订阅槽；句柄不复用，避免旧页面注销新订阅。 */
typedef struct {
    int handle;
    vs_bt_callback_t callback;
    void *user;
} subscription_t;
static vs_bt_backend_t backend;
static bool registered, polling, sampled, previous_ready;
static unsigned pending;
static int next_handle = 1;
static subscription_t subscriptions[8];
static vs_bt_snapshot_t previous;
static int available(void)
{
    return !registered ? -ENODEV : !backend.is_ready() ? -EAGAIN : 0;
}
static void dispatch_event(void *context)
{
    (void)context;
    vs_bt_poll();
    vs_events_raise(VS_EVENT_MEDIA);
}

int vs_bt_backend_register(const vs_bt_backend_t *value)
{
    if (!value || !value->start || !value->is_ready || !value->poll || !value->deinit ||
        !value->snapshot || !value->set_power || !value->start_scan || !value->stop_scan ||
        !value->pair_device || !value->remove_device || !value->connect_phone ||
        !value->disconnect_phone || !value->dial || !value->redial || !value->accept_call ||
        !value->hangup_call || !value->hold_call || !value->switch_call_audio ||
        !value->download_phonebook || !value->download_call_records ||
        !value->abort_pbap_download || !value->send_dtmf || !value->search_phonebook ||
        !value->filter_call_records || !value->set_auto_connect || !value->set_local_name ||
        !value->set_pairing_pin || !value->get_contact || !value->get_call_record ||
        !value->name_display_copy)
        return -EINVAL;
    if (registered)
        return -EALREADY;
    backend = *value;
    registered = true;
    vs_events_bind(VS_EVENT_BLUETOOTH, dispatch_event, NULL);
    vs_events_raise(VS_EVENT_BLUETOOTH);
    return 0;
}
int vs_bt_start(const char *path)
{
    return registered ? backend.start(path) : -ENODEV;
}
bool vs_bt_is_ready(void)
{
    return registered && backend.is_ready();
}
int vs_bt_get_snapshot(vs_bt_snapshot_t *out)
{
    if (!out)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    vs_bt_snapshot_t value = {0};
    backend.snapshot(&value);
    if (value.paired_count > VS_BT_DEVICE_MAX)
        value.paired_count = VS_BT_DEVICE_MAX;
    if (value.available_count > VS_BT_DEVICE_MAX)
        value.available_count = VS_BT_DEVICE_MAX;
    *out = value;
    return 0;
}
int vs_bt_set_power(bool enabled)
{
    int result = available();
    if (result)
        return result;
    backend.set_power(enabled);
    return 0;
}
int vs_bt_start_scan(void)
{
    int result = available();
    if (result)
        return result;
    backend.start_scan();
    return 0;
}
int vs_bt_stop_scan(void)
{
    int result = available();
    if (result)
        return result;
    backend.stop_scan();
    return 0;
}
int vs_bt_pair_device(const char *address)
{
    if (address == NULL || address[0] == 0 || strlen(address) >= 96)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    backend.pair_device(address);
    return 0;
}
int vs_bt_remove_device(const char *address)
{
    if (address == NULL || address[0] == 0 || strlen(address) >= 96)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    backend.remove_device(address);
    return 0;
}
int vs_bt_connect_phone(const char *address)
{
    if (address == NULL || address[0] == 0 || strlen(address) >= 96)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    backend.connect_phone(address);
    return 0;
}
int vs_bt_disconnect_phone(const char *address)
{
    if (address == NULL || address[0] == 0 || strlen(address) >= 96)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    backend.disconnect_phone(address);
    return 0;
}
int vs_bt_dial(const char *number)
{
    if (number == NULL || number[0] == 0 || strlen(number) >= 64)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    backend.dial(number);
    return 0;
}
int vs_bt_redial(void)
{
    int result = available();
    if (result)
        return result;
    backend.redial();
    return 0;
}
int vs_bt_accept_call(void)
{
    int result = available();
    if (result)
        return result;
    backend.accept_call();
    return 0;
}
int vs_bt_hangup_call(void)
{
    int result = available();
    if (result)
        return result;
    backend.hangup_call();
    return 0;
}
int vs_bt_hold_call(vs_bt_call_action_t action)
{
    if (action < VS_BT_CALL_ACTION_HOLD || action > VS_BT_CALL_ACTION_TERMINATE_AND_ACCEPT)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    backend.hold_call(action);
    return 0;
}
int vs_bt_switch_call_audio(bool phone_audio)
{
    int result = available();
    if (result)
        return result;
    backend.switch_call_audio(phone_audio);
    return 0;
}
int vs_bt_download_phonebook(void)
{
    int result = available();
    if (result)
        return result;
    backend.download_phonebook();
    return 0;
}
int vs_bt_download_call_records(void)
{
    int result = available();
    if (result)
        return result;
    backend.download_call_records();
    return 0;
}
int vs_bt_abort_pbap_download(void)
{
    int result = available();
    if (result)
        return result;
    backend.abort_pbap_download();
    return 0;
}
int vs_bt_send_dtmf(const char *code)
{
    if (code == NULL || code[0] == 0)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    backend.send_dtmf(code);
    return 0;
}
int vs_bt_search_phonebook(const char *keyword)
{
    if (keyword == NULL)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    backend.search_phonebook(keyword);
    return 0;
}
int vs_bt_filter_call_records(vs_bt_call_record_type_t type)
{
    if (type < VS_BT_CALL_RECORD_ALL || type > VS_BT_CALL_RECORD_MISSED)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    backend.filter_call_records(type);
    return 0;
}
int vs_bt_set_auto_connect(bool enabled)
{
    int result = available();
    if (result)
        return result;
    backend.set_auto_connect(enabled);
    return 0;
}
int vs_bt_set_local_name(const char *name)
{
    if (name == NULL || name[0] == 0 || strlen(name) > VS_BT_LOCAL_NAME_MAX_BYTES)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    backend.set_local_name(name);
    return 0;
}
int vs_bt_set_pairing_pin(const char *pin)
{
    if (pin == NULL || pin[0] == 0 || strlen(pin) >= 20)
        return -EINVAL;
    int result = available();
    if (result)
        return result;
    backend.set_pairing_pin(pin);
    return 0;
}
bool vs_bt_get_contact(size_t index, vs_bt_contact_t *out)
{
    if (!out || available())
        return false;
    vs_bt_contact_t value = {0};
    if (!backend.get_contact(index, &value))
        return false;
    *out = value;
    return true;
}
bool vs_bt_get_call_record(size_t index, vs_bt_call_record_type_t filter, vs_bt_call_record_t *out)
{
    if (!out || filter < VS_BT_CALL_RECORD_ALL || filter > VS_BT_CALL_RECORD_MISSED || available())
        return false;
    vs_bt_call_record_t value = {0};
    if (!backend.get_call_record(index, filter, &value))
        return false;
    *out = value;
    return true;
}
bool vs_bt_name_display_copy(char *dst, size_t capacity, const char *src)
{
    return registered && dst && capacity && src && backend.name_display_copy(dst, capacity, src);
}
void vs_bt_backend_notify(unsigned events)
{
    pending |= events & (VS_BT_EVENT_STATE | VS_BT_EVENT_OPEN_REQUEST | VS_BT_EVENT_HOME_REQUEST);
    vs_events_raise(VS_EVENT_BLUETOOTH);
}
int vs_bt_subscribe(vs_bt_callback_t callback, void *user)
{
    if (!callback)
        return -EINVAL;
    if (next_handle == INT_MAX)
        return -ENOSPC;
    for (size_t index = 0; index < 8; ++index)
        if (!subscriptions[index].handle) {
            subscriptions[index] = (subscription_t){next_handle++, callback, user};
            return subscriptions[index].handle;
        }
    return -ENOSPC;
}
void vs_bt_unsubscribe(int handle)
{
    for (size_t index = 0; index < 8; ++index)
        if (subscriptions[index].handle == handle)
            memset(&subscriptions[index], 0, sizeof(subscriptions[index]));
}
void vs_bt_poll(void)
{
    if (!registered || polling)
        return;
    polling = true;
    backend.poll();
    bool ready = vs_bt_is_ready();
    vs_bt_snapshot_t value = {0};
    if (ready)
        vs_bt_get_snapshot(&value);
    if (!sampled || ready != previous_ready || memcmp(&value, &previous, sizeof(value)))
        pending |= VS_BT_EVENT_STATE;
    previous = value;
    previous_ready = ready;
    sampled = true;
    unsigned events = pending;
    pending = 0;
    subscription_t current[8];
    memcpy(current, subscriptions, sizeof(current));
    if (events)
        for (size_t index = 0; index < 8; ++index) {
            if (current[index].handle && subscriptions[index].handle == current[index].handle)
                current[index].callback(events, current[index].user);
        }
    polling = false;
}
void vs_bt_deinit(void)
{
    if (polling)
        return;
    if (registered)
        backend.deinit();
    memset(&backend, 0, sizeof(backend));
    memset(subscriptions, 0, sizeof(subscriptions));
    memset(&previous, 0, sizeof(previous));
    registered = false;
    vs_events_bind(VS_EVENT_BLUETOOTH, NULL, NULL);
    sampled = false;
    previous_ready = false;
    pending = 0;
}
