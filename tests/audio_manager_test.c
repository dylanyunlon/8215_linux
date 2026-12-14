/**
 * @file audio_manager_test.c
 * @brief 使用 HAL 测试替身验证路由、增益与真实焦点管理器的协作。
 */

#include <assert.h>
#include <stddef.h>
#include "../audio/vs_audio.h"
#include "../audio/vs_audio_focus.h"
#include "../settings/vs_settings.h"
#include <mw/hal_audio.h>

int vs_audio_pcm_policy_init(void)
{
    return 0;
}
void vs_audio_pcm_policy_deinit(void)
{
}

static int amp_on;
static int route_on;
static int fail_start;
static int fail_mute;
static int fail_stop;
static int volume_value = 80;
static int remembered_volume[VS_AUDIO_VOLUME_COUNT] = {50, 50, 50, 50};
static bool parameters_ready = true;
static bool fail_save;

int vs_setting_read(vs_setting_e key, int32_t *out)
{
    if (!parameters_ready) return VS_SETTING_ERR_NOT_READY;
    assert(key >= VS_SETTING_MEDIA_VOLUME && key <= VS_SETTING_RING_VOLUME);
    *out = remembered_volume[key - VS_SETTING_MEDIA_VOLUME];
    return 0;
}

int vs_setting_write(vs_setting_e key, int32_t value)
{
    if (fail_save) return VS_SETTING_ERR_BACKEND;
    assert(key >= VS_SETTING_MEDIA_VOLUME && key <= VS_SETTING_RING_VOLUME);
    remembered_volume[key - VS_SETTING_MEDIA_VOLUME] = value;
    return 0;
}
static int fail_volume;
static hal_audio_volume_changed_cb_t test_volume_callback;
static void *test_volume_context;
static unsigned volume_notifications;
static unsigned int decoder_gain;
static int fail_gain;
static int fail_gain_reset;

int hal_audio_set_decoder_gain(unsigned int gain)
{
    if (fail_gain)
        return -5;
    decoder_gain = gain;
    return 0;
}

int hal_audio_reset_decoder_gain(void)
{
    if (fail_gain_reset)
        return -5;
    decoder_gain = 0;
    return 0;
}

/** 路由夹具同步后端回调契约，来源通知的线程及派发另由 settings 永久测试验证。 */
void hal_audio_set_volume_changed_callback(hal_audio_volume_changed_cb_t callback, void *context)
{
    test_volume_callback = callback;
    test_volume_context = context;
}

void vs_settings_runtime_notify(unsigned changes)
{
    assert(changes == VS_SETTINGS_RUNTIME_VOLUME);
    ++volume_notifications;
}

int hal_audio_set_volume(int volume)
{
    if (fail_volume)
        return -5;
    volume_value = volume;
    if (test_volume_callback != NULL) {
        test_volume_callback(test_volume_context);
    }
    return 0;
}

int hal_audio_get_volume(int *volume)
{
    if (fail_volume)
        return -5;
    *volume = volume_value;
    return 0;
}

int hal_audio_output_start(void)
{
    if (fail_start)
        return -5;
    amp_on = 1;
    return 0;
}
int hal_audio_output_stop(void)
{
    if (fail_stop)
        return -5;
    amp_on = 0;
    return 0;
}

int hal_audio_linein_start(void)
{
    if (fail_start)
        return -5;
    route_on = 1;
    return 0;
}
int hal_audio_linein_set_mute(int muted)
{
    if (fail_mute)
        return -5;
    amp_on = !muted;
    return 0;
}
int hal_audio_linein_stop(void)
{
    if (fail_stop)
        return -5;
    amp_on = 0;
    route_on = 0;
    return 0;
}

#include "../audio/audiofocusmanager.c"
#include "../audio/audiomanager.c"

/* 模拟数字源 adapter 获失焦时控制输出，测试真实仲裁器与路由的协作。 */
static void digital_focus_changed(const audio_focus_change_info_t *info, void *user)
{
    vs_audio_source_t source = *(vs_audio_source_t *)user;
    int enabled = info->state == FOCUS_GRANTED || info->state == FOCUS_GRANTED_TRANSIENT ||
                  info->state == FOCUS_GRANTED_TRANSIENT_MAY_DUCK;
    assert(vs_audio_set_output_active(source, enabled) == 0);
}

/* 依次覆盖路由失败、增益恢复、通话抢占与统一焦点身份转换。 */
int main(void)
{
    _Static_assert(VS_AUDIO_FOCUS_RADIO == 1, "radio focus ID");
    _Static_assert(VS_AUDIO_FOCUS_LOCAL_MUSIC == 2, "local music focus ID");
    _Static_assert(VS_AUDIO_FOCUS_BLUETOOTH == 3, "Bluetooth focus ID");
    _Static_assert(VS_AUDIO_FOCUS_CARPLAY == 4, "CarPlay focus ID");
    int volume = -1;
    assert(vs_audio_set_volume(50) == -ENODEV);
    assert(vs_audio_get_volume(&volume) == -ENODEV && volume == -1);
    vs_audio_status_t status;
    audio_focus_request_t call = {VS_AUDIO_FOCUS_CARPLAY, FOCUS_CALL, FOCUS_GRANTED_TRANSIENT};
    audio_focus_request_t music = {VS_AUDIO_FOCUS_LOCAL_MUSIC, FOCUS_MUSIC, FOCUS_GRANTED};
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) < 0);
    parameters_ready = false;
    assert(vs_audio_init() == -EAGAIN);
    parameters_ready = true;
    fail_volume = 1;
    assert(vs_audio_init() == -5);
    fail_volume = 0;
    assert(vs_audio_init() == 0);
    assert(volume_value == 50);
    for (int type = 0; type < VS_AUDIO_VOLUME_COUNT; ++type) {
        int stored = -1;
        assert(vs_audio_get_category_volume((vs_audio_volume_type_t)type, &stored) == 0);
        assert(stored == 50);
    }
    assert(vs_audio_set_category_volume(VS_AUDIO_VOLUME_NAVIGATION, 0) == 0);
    assert(vs_audio_set_category_volume(VS_AUDIO_VOLUME_CALL, 35) == 0);
    assert(vs_audio_set_category_volume(VS_AUDIO_VOLUME_RING, 75) == 0);
    assert(volume_value == 50);
    assert(remembered_volume[VS_AUDIO_VOLUME_NAVIGATION] == 0);
    assert(remembered_volume[VS_AUDIO_VOLUME_CALL] == 35);
    assert(remembered_volume[VS_AUDIO_VOLUME_RING] == 75);
    assert(vs_audio_set_category_volume(VS_AUDIO_VOLUME_COUNT, 50) == -EINVAL);
    assert(vs_audio_get_category_volume(VS_AUDIO_VOLUME_MEDIA, NULL) == -EINVAL);
    fail_save = true;
    assert(vs_audio_set_volume(20) == -EIO && volume_value == 50);
    assert(remembered_volume[VS_AUDIO_VOLUME_MEDIA] == 50);
    fail_save = false;
    assert(test_volume_callback != NULL && volume_notifications == 3);
    assert(vs_audio_get_volume(&volume) == 0 && volume == 50);
    assert(vs_audio_get_volume(NULL) == -EINVAL);
    assert(vs_audio_set_volume(-1) == -EINVAL);
    assert(vs_audio_set_volume(101) == -EINVAL);
    for (int index = 0; index <= 100; index++) {
        assert(vs_audio_set_volume(index) == 0);
        assert(vs_audio_get_volume(&volume) == 0 && volume == index);
    }
    fail_volume = 1;
    unsigned notifications_before_failure = volume_notifications;
    assert(vs_audio_set_volume(20) == -5 && volume_value == 100);
    assert(volume_notifications == notifications_before_failure);
    volume = 42;
    assert(vs_audio_get_volume(&volume) == -5 && volume == 42);
    fail_volume = 0;
    assert(vs_audio_set_volume(35) == 0);
    assert(vs_audio_select_source((vs_audio_source_t)99) < 0);
    fail_gain = 1;
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) == -5);
    assert(!route_on && decoder_gain == 0);
    fail_gain = 0;
    vs_audio_deinit();
    assert(test_volume_callback == NULL);
    volume_value = 80;
    assert(vs_audio_init() == 0);
    assert(volume_value == 35);
    assert(vs_audio_get_category_volume(VS_AUDIO_VOLUME_NAVIGATION, &volume) == 0 && volume == 0);
    assert(vs_audio_get_category_volume(VS_AUDIO_VOLUME_CALL, &volume) == 0 && volume == 35);
    assert(vs_audio_get_category_volume(VS_AUDIO_VOLUME_RING, &volume) == 0 && volume == 75);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) == 0 && amp_on);
    assert(decoder_gain == 0x20000u);
    assert(vs_audio_set_mute(true) == 0 && !amp_on && route_on);
    assert(vs_audio_get_volume(&volume) == 0 && volume == 35);
    assert(vs_audio_set_volume(48) == 0 && !amp_on && route_on);
    assert(audiofocusmanager_request_focus(&call) == 0 && !route_on);
    assert(decoder_gain == 0);
    audiofocusmanager_release_focus(VS_AUDIO_FOCUS_CARPLAY);
    assert(route_on && !amp_on);
    assert(decoder_gain == 0x20000u);
    assert(vs_audio_get_volume(&volume) == 0 && volume == 48);
    assert(vs_audio_set_mute(false) == 0 && amp_on);
    assert(vs_audio_get_volume(&volume) == 0 && volume == 48);
    assert(audiofocusmanager_request_focus(&call) == 0 && !route_on);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) < 0 && !route_on);
    audiofocusmanager_release_focus(VS_AUDIO_FOCUS_CARPLAY);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) == 0 && amp_on);
    assert(audiofocusmanager_request_focus(&music) == 0 && !route_on);
    audiofocusmanager_release_focus(VS_AUDIO_FOCUS_LOCAL_MUSIC);
    assert(!route_on);
    fail_start = 1;
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) < 0 && !route_on);
    fail_start = 0;
    fail_mute = 1;
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) < 0 && !route_on);
    fail_mute = 0;
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) == 0 && amp_on);
    fail_stop = 1;
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_NONE) < 0);
    fail_stop = 0;
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_NONE) == 0 && !route_on);
    vs_audio_get_status(&status);
    assert(status.active_source == VS_AUDIO_SOURCE_NONE && !status.has_focus);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_RADIO, true) == -EINVAL);
    fail_gain = 1;
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, true) == -5);
    assert(decoder_gain == 0 && !amp_on);
    fail_gain = 0;
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, true) == 0 && amp_on &&
           !route_on);
    assert(decoder_gain == 0x20000u);
    decoder_gain = 0;
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, true) == 0);
    assert(decoder_gain == 0x20000u);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, true) == 0);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, true) == -EBUSY);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, false) == 0 && amp_on);
    assert(vs_audio_set_mute(true) == 0 && !amp_on && !route_on);
    assert(vs_audio_set_mute(false) == 0 && amp_on);
    fail_stop = 1;
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, false) == -5);
    vs_audio_get_status(&status);
    assert(status.active_source == VS_AUDIO_SOURCE_BLUETOOTH_MUSIC);
    fail_stop = 0;
    fail_gain_reset = 1;
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, false) == -5);
    vs_audio_get_status(&status);
    assert(status.active_source == VS_AUDIO_SOURCE_BLUETOOTH_MUSIC);
    fail_gain_reset = 0;
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, false) == 0 && !amp_on);
    assert(decoder_gain == 0);
    fail_start = 1;
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, true) == -5);
    fail_start = 0;
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, true) == 0 && amp_on &&
           !route_on);
    assert(decoder_gain == 0);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, false) == 0 && amp_on);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, false) == 0 && !amp_on);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_LOCAL_MUSIC) == 0 && amp_on && !route_on);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) == 0 && amp_on && route_on);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC) == 0 && amp_on && !route_on);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_NONE) == 0 && !amp_on);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) == 0 && amp_on && route_on);
    assert(vs_audio_set_mute(true) == 0 && !amp_on && route_on);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_NONE) == 0 && !route_on);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, true) == 0 && amp_on);
    assert(vs_audio_set_mute(true) == 0 && !amp_on);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, false) == 0);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, true) == 0 && amp_on);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, false) == 0);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, true) == 0 && !amp_on);
    assert(vs_audio_set_mute(false) == 0 && amp_on);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, false) == 0);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) == 0 && !amp_on && route_on);
    assert(vs_audio_set_mute(false) == 0 && amp_on);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_NONE) == 0);
    vs_audio_source_t local_source = VS_AUDIO_SOURCE_LOCAL_MUSIC;
    vs_audio_source_t bluetooth_source = VS_AUDIO_SOURCE_BLUETOOTH_MUSIC;
    audio_focus_request_t local_request = {VS_AUDIO_FOCUS_LOCAL_MUSIC, FOCUS_MUSIC, FOCUS_GRANTED};
    audio_focus_request_t bluetooth_request = {VS_AUDIO_FOCUS_BLUETOOTH, FOCUS_MUSIC,
                                               FOCUS_GRANTED};
    audiofocusmanager_register_focus_callback(VS_AUDIO_FOCUS_LOCAL_MUSIC, digital_focus_changed,
                                              &local_source);
    audiofocusmanager_register_focus_callback(VS_AUDIO_FOCUS_BLUETOOTH, digital_focus_changed,
                                              &bluetooth_source);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) == 0 && route_on);
    assert(audiofocusmanager_request_focus(&bluetooth_request) == 0 && amp_on && !route_on);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_NONE) == 0 && amp_on);
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) == 0 && amp_on && route_on);
    assert(audiofocusmanager_request_focus(&local_request) == 0 && amp_on && !route_on);
    assert(audiofocusmanager_request_focus(&bluetooth_request) == 0 && amp_on && !route_on);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, false) == 0 && amp_on);
    assert(audiofocusmanager_request_focus(&call) == 0 && !amp_on);
    audiofocusmanager_release_focus(VS_AUDIO_FOCUS_CARPLAY);
    assert(amp_on && !route_on);
    assert(vs_audio_set_output_active(VS_AUDIO_SOURCE_BLUETOOTH_MUSIC, false) == 0);
    audiofocusmanager_release_focus(VS_AUDIO_FOCUS_BLUETOOTH);
    assert(!amp_on);
    audiofocusmanager_unregister_focus_callback(VS_AUDIO_FOCUS_LOCAL_MUSIC);
    audiofocusmanager_unregister_focus_callback(VS_AUDIO_FOCUS_BLUETOOTH);
    focus_owner_info_t owner;
    assert(vs_audio_select_source(VS_AUDIO_SOURCE_RADIO) == 0);
    assert(audiofocusmanager_get_owner_info(&owner) && owner.id == VS_AUDIO_FOCUS_RADIO);
    assert(audiofocusmanager_request_focus(&local_request) == 0);
    assert(audiofocusmanager_get_owner_info(&owner) && owner.id == VS_AUDIO_FOCUS_LOCAL_MUSIC);
    assert(audiofocusmanager_request_focus(&bluetooth_request) == 0);
    assert(audiofocusmanager_get_owner_info(&owner) && owner.id == VS_AUDIO_FOCUS_BLUETOOTH);
    assert(audiofocusmanager_request_focus(&call) == 0);
    assert(audiofocusmanager_get_owner_info(&owner) && owner.id == VS_AUDIO_FOCUS_CARPLAY);
    audiofocusmanager_release_focus(call.id);
    assert(audiofocusmanager_get_owner_info(&owner) && owner.id == VS_AUDIO_FOCUS_BLUETOOTH);
    bluetooth_request.focus_type = FOCUS_CALL;
    bluetooth_request.state = FOCUS_GRANTED_TRANSIENT;
    assert(audiofocusmanager_request_focus(&bluetooth_request) == 0);
    assert(audiofocusmanager_get_owner_info(&owner) && owner.id == VS_AUDIO_FOCUS_BLUETOOTH &&
           owner.focus_type == FOCUS_CALL);
    bluetooth_request.focus_type = FOCUS_MUSIC;
    bluetooth_request.state = FOCUS_GRANTED;
    assert(audiofocusmanager_request_focus(&bluetooth_request) == 0);
    assert(audiofocusmanager_get_owner_info(&owner) && owner.id == VS_AUDIO_FOCUS_BLUETOOTH &&
           owner.focus_type == FOCUS_MUSIC);
    audiofocusmanager_release_focus(bluetooth_request.id);
    assert(!audiofocusmanager_get_owner_info(&owner));
    vs_audio_deinit();
    vs_audio_deinit();
    assert(vs_audio_init() == 0);
    vs_audio_deinit();
    puts("VS_AUDIO_TEST_PASS");
    return 0;
}
