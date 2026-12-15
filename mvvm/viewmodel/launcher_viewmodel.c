#include "launcher_viewmodel.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static void notify(launcher_viewmodel_t *vm, unsigned changes)
{
    if (vm->started && vm->changed)
        vm->changed(changes, vm->context);
}
static bool signal_value(const launcher_viewmodel_t *vm, vs_signal_e signal, int32_t *value)
{
    if (!vm->vehicle->valid[signal] || vm->vehicle->signals[signal] == INT32_MIN)
        return false;
    *value = vm->vehicle->signals[signal];
    return true;
}
/** 单位和数值格式化属于本页展示策略；Model 仍保留原始数据。 */
static void vehicle_values(launcher_viewmodel_t *vm)
{
    int32_t value;
    bool imperial = vm->vehicle->unit_valid && vm->vehicle->unit == 1;
    int speed = signal_value(vm, VS_SIGNAL_SPEED, &value) ? value : 0;
    if (speed < 0)
        speed = 0;
    if (speed > 199)
        speed = 199;
    if (imperial)
        speed = (int)(speed * 0.62137);
    snprintf(vm->speed, sizeof(vm->speed), "%d", speed);
    snprintf(vm->speed_unit, sizeof(vm->speed_unit), "%s", imperial ? "mph" : "km/h");
    struct field {
        vs_signal_e signal;
        char *text;
        size_t capacity;
        int divisor;
        bool distance;
    };
    struct field fields[] = {
        {VS_SIGNAL_BATTERY, vm->battery, sizeof(vm->battery), 1, false},
        {VS_SIGNAL_RPM, vm->rpm, sizeof(vm->rpm), 1, false},
        {VS_SIGNAL_AMBIENT_TEMPERATURE, vm->ambient, sizeof(vm->ambient), 1, false},
        {VS_SIGNAL_COOLANT_TEMPERATURE, vm->coolant, sizeof(vm->coolant), 10, false},
        {VS_SIGNAL_ODOMETER, vm->odometer, sizeof(vm->odometer), 1000, true},
        {VS_SIGNAL_TRIP_A, vm->trip, sizeof(vm->trip), 10, true}};
    for (unsigned index = 0; index < sizeof(fields) / sizeof(fields[0]); ++index) {
        struct field *field = &fields[index];
        field->text[0] = 0;
        if (!signal_value(vm, field->signal, &value))
            continue;
        double number = (double)value / field->divisor;
        if (field->distance && imperial)
            number *= 0.62137;
        snprintf(field->text, field->capacity, "%d%s", (int)number,
                 field->distance ? (imperial ? "mi" : "km") : "");
    }
    vm->battery_level = signal_value(vm, VS_SIGNAL_BATTERY, &value) && value >= 0 && value <= 100
                            ? (value * 8 + 50) / 100
                            : -1;
    vm->coolant_level =
        signal_value(vm, VS_SIGNAL_COOLANT_LEVEL, &value) && value >= 1 && value <= 5
            ? (value - 1) * 2
            : -1;
    if (vm->vehicle->clock_valid) {
        const vs_datetime_t *clock = &vm->vehicle->clock;
        snprintf(vm->date, sizeof(vm->date), "%04d/%02d/%02d", (int)clock->year, (int)clock->month,
                 (int)clock->day);
    }
}
static void vehicle_changed(const vehicle_model_t *model, vehicle_model_change_t change,
                            vs_signal_e signal, void *context)
{
    launcher_viewmodel_t *vm = context;
    (void)model;
    if (change == VEHICLE_MODEL_SIGNAL && signal != VS_SIGNAL_SPEED && signal != VS_SIGNAL_RPM &&
        signal != VS_SIGNAL_BATTERY && signal != VS_SIGNAL_AMBIENT_TEMPERATURE &&
        signal != VS_SIGNAL_COOLANT_TEMPERATURE && signal != VS_SIGNAL_COOLANT_LEVEL &&
        signal != VS_SIGNAL_ODOMETER && signal != VS_SIGNAL_TRIP_A)
        return;
    vehicle_values(vm);
    notify(vm, change == VEHICLE_MODEL_CLOCK ? LAUNCHER_CHANGED_CLOCK : LAUNCHER_CHANGED_VEHICLE);
}
static void media_values(launcher_viewmodel_t *vm)
{
    vm->frequency[0] = 0;
    if (vm->radio) {
        if (!VS_RADIO_BAND_IS_FM(vm->radio->info.band))
            snprintf(vm->frequency, sizeof(vm->frequency), "%d", vm->radio->info.freq);
        else
            snprintf(vm->frequency, sizeof(vm->frequency), "%.1f", vm->radio->info.freq / 1000.0);
    }
    vm->playing = false;
    vm->title[0] = vm->artist[0] = 0;
    if (vm->media == LAUNCHER_MEDIA_BLUETOOTH) {
        vm->playing = vm->media_model->bluetooth.playing;
        snprintf(vm->title, sizeof(vm->title), "%s", vm->media_model->bluetooth.title);
        snprintf(vm->artist, sizeof(vm->artist), "%s", vm->media_model->bluetooth.artist);
    } else if (vm->media == LAUNCHER_MEDIA_MUSIC) {
        vm->playing = vm->media_model->music.state == VS_MUSIC_PLAYING;
        snprintf(vm->title, sizeof(vm->title), "%s", vm->media_model->music.title);
        snprintf(vm->artist, sizeof(vm->artist), "%s", vm->media_model->music.artist);
    }
}
#ifdef HCN_APP_HAVE_BT
/** 只在连接/开关来源事件上执行区域切换和搜索策略。 */
static void reconcile_bluetooth(launcher_viewmodel_t *vm)
{
    /* 投屏显示及连接期间不由蓝牙状态抢占区域；SDK 可能临时切换蓝牙通路。 */
    if (vm->projection || vm->projection_pending || vm->projection_connected)
        return;
    const vs_bt_snapshot_t *bt = &vm->bluetooth->snapshot;
    bool connected = bt->phone_connected || vm->media_model->bluetooth.connected;
    if (vm->media == LAUNCHER_MEDIA_BT_SETTINGS && connected)
        (void)launcher_viewmodel_select(vm, LAUNCHER_MEDIA_BLUETOOTH);
    else if (vm->media == LAUNCHER_MEDIA_BLUETOOTH && !connected)
        (void)launcher_viewmodel_select(vm, LAUNCHER_MEDIA_BT_SETTINGS);
    if (vm->media == LAUNCHER_MEDIA_BT_SETTINGS) {
        if (bt->power_on && vs_bt_is_ready() && (vm->scan_pending || !vm->power_seen)) {
            if (vs_bt_start_scan() == 0)
                vm->scan_pending = false;
        }
        vm->power_seen = bt->power_on;
    }
}
static void bluetooth_changed(unsigned changes, void *context)
{
    launcher_viewmodel_t *vm = context;
    (void)changes;
    reconcile_bluetooth(vm);
    notify(vm, LAUNCHER_CHANGED_BLUETOOTH | LAUNCHER_CHANGED_MEDIA);
}
#endif
static void media_changed(unsigned changes, void *context)
{
    launcher_viewmodel_t *vm = context;
    (void)changes;
#ifdef HCN_APP_HAVE_BT
    reconcile_bluetooth(vm);
#endif
    media_values(vm);
    notify(vm, LAUNCHER_CHANGED_MEDIA);
}
static void radio_changed(unsigned changes, void *context)
{
    launcher_viewmodel_t *vm = context;
    (void)changes;
    media_values(vm);
    if (vm->media == LAUNCHER_MEDIA_RADIO)
        notify(vm, LAUNCHER_CHANGED_MEDIA);
}

static void projection_changed(void *context)
{
    launcher_viewmodel_t *vm = context;
    const vs_projection_snapshot_t *projection = &projection_model_get()->projection;
    const vs_projection_state_t *state = &projection->state;
    bool was_active = vm->projection || vm->projection_pending || vm->projection_connected;
    vm->projection_connected = state->connected;
    vm->projection =
        state->visible && (projection->mode == VS_PROJECTION_DEMO ||
        (state->connected && state->display_allowed && state->video_ready));
    vm->projection_pending =
        state->phase == VS_PROJECTION_PREPARING || state->phase == VS_PROJECTION_CONNECTING;
#ifdef HCN_APP_HAVE_BT
    if (was_active && !vm->projection_pending && !vm->projection_connected)
        reconcile_bluetooth(vm);
#else
    (void)was_active;
#endif
    notify(vm, LAUNCHER_CHANGED_PRESENTATION);
}

static void settings_changed(unsigned changes, void *context)
{
    if (changes & SETTINGS_MODEL_LANGUAGE)
        notify(context, LAUNCHER_CHANGED_ALL);
}

int launcher_viewmodel_select(launcher_viewmodel_t *vm, launcher_media_t media)
{
    vs_media_source_t source = media == LAUNCHER_MEDIA_MUSIC       ? VS_MEDIA_LOCAL_MUSIC
                               : media == LAUNCHER_MEDIA_RADIO     ? VS_MEDIA_RADIO
                               : media == LAUNCHER_MEDIA_BLUETOOTH ? VS_MEDIA_BLUETOOTH
                                                                   : VS_MEDIA_NONE;
    int result = vs_media_select(source);
    if (result != 0)
        return result;
#ifdef HCN_APP_HAVE_BT
    if (vm->media == LAUNCHER_MEDIA_BT_SETTINGS && media != vm->media &&
        vm->bluetooth->snapshot.scanning)
        (void)vs_bt_stop_scan();
#endif
    (void)vs_projection_set_visible(false);
    vm->media = media;
    vm->projection = false;
    vm->projection_pending = false;
    media_values(vm);
    notify(vm, LAUNCHER_CHANGED_MEDIA | LAUNCHER_CHANGED_PRESENTATION);
    return 0;
}
int launcher_viewmodel_start(launcher_viewmodel_t *vm, launcher_changed_cb_t changed, void *context)
{
    if (vm == NULL || changed == NULL) {
        return -EINVAL;
    }
    memset(vm, 0, sizeof(*vm));
    vm->media = LAUNCHER_MEDIA_MUSIC;
    vm->projection_connected = false;
    vm->changed = changed;
    vm->context = context;
    int result = projection_model_subscribe(projection_changed, vm, &vm->projection_subscription);
    if (result == 0)
        result = vehicle_model_subscribe(vehicle_changed, vm, &vm->vehicle_subscription);
    if (result == 0)
        result = media_model_subscribe(media_changed, vm, &vm->media_subscription);
    if (result == 0)
        result = radio_model_subscribe(radio_changed, vm, &vm->radio_subscription);
    if (result == 0)
        result = settings_model_subscribe(settings_changed, vm, &vm->settings_subscription);
#ifdef HCN_APP_HAVE_BT
    if (result == 0)
        result = bluetooth_model_subscribe(bluetooth_changed, vm, &vm->bluetooth_subscription);
    vm->bluetooth = bluetooth_model_get();
#endif
    if (result != 0) {
        launcher_viewmodel_stop(vm);
        return result;
    }
    vm->vehicle = vehicle_model_get();
    vm->media_model = media_model_get();
    vm->radio = radio_model_get();
    vehicle_values(vm);
    media_values(vm);
    projection_changed(vm);
    vm->started = true;
    return 0;
}
void launcher_viewmodel_stop(launcher_viewmodel_t *vm)
{
    if (vm == NULL) {
        return;
    }
    bool started = vm->started;
    vm->started = false;
    if (started)
        (void)vs_projection_set_visible(false);
    vm->projection = vm->projection_connected = vm->projection_pending = false;
    if (vm->projection_subscription)
        (void)projection_model_unsubscribe(vm->projection_subscription);
    vm->projection_subscription = 0;
    if (vm->vehicle_subscription)
        (void)vehicle_model_unsubscribe(vm->vehicle_subscription);
    if (vm->media_subscription)
        media_model_unsubscribe(vm->media_subscription);
#ifdef HCN_APP_HAVE_BT
    if (vm->bluetooth_subscription)
        bluetooth_model_unsubscribe(vm->bluetooth_subscription);
#endif
    if (vm->radio_subscription)
        (void)radio_model_unsubscribe(vm->radio_subscription);
    if (vm->settings_subscription)
        (void)settings_model_unsubscribe(vm->settings_subscription);
    vm->radio_subscription = vm->settings_subscription = 0;
    vm->vehicle_subscription = vm->media_subscription = vm->bluetooth_subscription = 0;
}
void launcher_viewmodel_projection(launcher_viewmodel_t *vm, bool connected)
{
    if (vm == NULL || !vm->started) {
        return;
    }
    (void)connected;
    projection_changed(vm);
}
int launcher_viewmodel_projection_region(launcher_viewmodel_t *vm,
                                         const vs_projection_region_t *region)
{
    if (vm == NULL || !vm->started)
        return -EINVAL;
    return vs_projection_set_region(region);
}

int launcher_viewmodel_projection_touch(launcher_viewmodel_t *vm, bool pressed, int x, int y)
{
    if (vm == NULL || !vm->started)
        return -EINVAL;
    return vs_projection_touch(pressed, x, y);
}

int launcher_viewmodel_projection_hide(launcher_viewmodel_t *vm)
{
    if (vm == NULL || !vm->started)
        return -EINVAL;
    return vs_projection_set_visible(false);
}

int launcher_viewmodel_command(launcher_viewmodel_t *vm, const char *command)
{
    if (vm == NULL || !vm->started || command == NULL) {
        return -EINVAL;
    }
    if (strcmp(command, "toggle_projection") == 0) {
        vs_projection_snapshot_t snapshot;
        int result = vs_projection_get_snapshot(&snapshot);
        if (result != 0)
            return result;
        const vs_projection_state_t state = snapshot.state;
        if (state.visible || state.phase == VS_PROJECTION_PREPARING ||
            state.phase == VS_PROJECTION_CONNECTING)
            return vs_projection_set_visible(false);
        if (state.connected)
            return vs_projection_set_visible(true);
        return vs_projection_connect();
    }
    if (strcmp(command, "select_radio") == 0)
        return launcher_viewmodel_select(vm, LAUNCHER_MEDIA_RADIO);
    if (strcmp(command, "select_music") == 0)
        return launcher_viewmodel_select(vm, LAUNCHER_MEDIA_MUSIC);
    if (strcmp(command, "select_bluetooth") == 0) {
#ifdef HCN_APP_HAVE_BT
        int result = vs_bt_start(NULL);
        if (result != 0)
            return result;
        vm->scan_pending = true;
        vm->power_seen = false;
        result = launcher_viewmodel_select(vm, vm->bluetooth->snapshot.phone_connected ||
                                                       vm->media_model->bluetooth.connected
                                                   ? LAUNCHER_MEDIA_BLUETOOTH
                                                   : LAUNCHER_MEDIA_BT_SETTINGS);
        reconcile_bluetooth(vm);
        return result;
#else
        return launcher_viewmodel_select(vm, LAUNCHER_MEDIA_BT_SETTINGS);
#endif
    }
#ifdef HCN_APP_HAVE_BT
    if (strcmp(command, "bt_power") == 0)
        return vs_bt_set_power(!vm->bluetooth->snapshot.power_on);
    if (strncmp(command, "bt_connect_", 11) == 0) {
        if (strlen(command) != 12) {
            return -EINVAL;
        }
        int index = command[11] - '0';
        const vs_bt_snapshot_t *bt = &vm->bluetooth->snapshot;
        if (index < 0 || index >= 2)
            return -EINVAL;
        if (index < bt->paired_count)
            return vs_bt_connect_phone(bt->paired_addresses[index]);
        index -= (int)bt->paired_count;
        return index < bt->available_count ? vs_bt_connect_phone(bt->available_addresses[index])
                                           : -ENOENT;
    }
#endif
    bool play = strcmp(command, "media_play") == 0;
    bool next = strcmp(command, "media_next") == 0;
    if (!play && !next && strcmp(command, "media_previous") != 0)
        return -EINVAL;
    if (vm->media == LAUNCHER_MEDIA_RADIO) {
        if (vs_radio_is_scanning())
            (void)vs_radio_scan_stop();
        return play ? vs_radio_scan_as(18)
                    : vs_radio_scan(next ? VS_RADIO_SCAN_UP : VS_RADIO_SCAN_DOWN);
    }
#ifdef HCN_APP_HAVE_BT
    if (vm->media == LAUNCHER_MEDIA_BLUETOOTH)
        return play ? vs_bt_music_play_pause() : next ? vs_bt_music_next() : vs_bt_music_previous();
#endif
#ifdef HCN_APP_HAVE_MUSIC
    if (vm->media == LAUNCHER_MEDIA_MUSIC)
        return play ? vs_music_play_pause() : next ? vs_music_next() : vs_music_previous();
#endif
    return -ENODEV;
}
