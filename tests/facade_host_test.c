#include <errno.h>
#include "../vehicle_services.h"
#include "mock_mw/mock_mw.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stddef.h>
#include <stdio.h>

static int s_calls;
static int32_t s_value;

static void on_speed(vs_signal_e id, int32_t value, void *context)
{
    (void)context;
    assert(id == VS_SIGNAL_SPEED);
    ++s_calls;
    s_value = value;
}

int main(void)
{
    int32_t value = 123;
    vs_subscription_t handle;

    assert(vs_has_capability(VS_CAP_SIGNALS));
    assert(vs_has_capability(VS_CAP_SETTINGS));
    assert(!vs_has_capability(VS_CAP_LIGHT_SENSOR));
    assert(!vs_has_capability(VS_CAP_COUNT));
    assert(!vs_has_capability((vs_capability_e)-1));
    test_mw_init_result = -1;
    assert(vs_init() == -1);
    assert(vs_signal_read(VS_SIGNAL_SPEED, &value) == VS_SIGNAL_ERR_NOT_READY);
    assert(value == 123);
    test_mw_init_result = 0;
    assert(vs_boot() == 0);
    assert(vs_signal_read(VS_SIGNAL_SPEED, &value) == VS_SIGNAL_ERR_NOT_READY);
    assert(vs_init() == 0);
    assert(vs_init() == 0 && test_mw_init_calls == 2);
    assert(test_vehicle_callback != NULL);
    assert(vs_signal_subscribe(VS_SIGNAL_SPEED, on_speed, NULL, &handle) == 0);
    vehicle_set_data(VEH_SPEED_CURRENT, 0);
    assert(vs_signal_read(VS_SIGNAL_SPEED, &value) == 0 && value == 0);
    vehicle_set_data(VEH_SPEED_CURRENT, 35);
    assert(s_calls == 0);
    assert(vs_signal_dispatch() == 1 && s_calls == 1 && s_value == 35);
    for (unsigned index = 0; index < VS_SIGNAL_COUNT; ++index) {
        const vs_signal_descriptor_t *descriptor = vs_signal_descriptor((vs_signal_e)index);
        assert(descriptor != NULL && descriptor->id == (vs_signal_e)index);
        assert(descriptor->name != NULL && descriptor->unit != NULL);
    }
    assert(vs_signal_descriptor(VS_SIGNAL_COUNT) == NULL);
    assert(vs_ota_page_set(3) == -1);
    assert(vs_ota_page_set(1) == 0);
    assert(vehicle_get_data(VEH_ENTER_OTA_PAGE_STATE) == 1);
    vehicle_set_data(VEH_MILEAGE_CHANGE_MSG, 2);
    vs_mileage_change_ack();
    assert(vehicle_get_data(VEH_MILEAGE_CHANGE_MSG) == 0);
    assert(vs_setting_write(VS_SETTING_LANGUAGE, 1) == VS_SETTING_ERR_NOT_READY);
    test_param_ready = true;
    assert(vs_language_set(1) == 0 && vs_language_get() == 1);
    assert(vs_unit_set(256) == -1);
    assert(vs_unit_set(1) == 0 && vs_unit_get() == 1);
    assert(vs_theme_mode_set(VS_THEME_MODE_AUTO) == 0);
    assert(vs_theme_mode_get() == VS_THEME_MODE_AUTO);
    test_param_io_ok = false;
    assert(vs_setting_read(VS_SETTING_THEME, &value) == VS_SETTING_ERR_BACKEND);
    assert(value == 0);
    assert(vs_language_set(0) == -1);
    assert(vs_datetime_get(NULL) == -1);
    assert(vs_datetime_set(NULL) == -EINVAL);
    vs_datetime_t invalid_time = {2026, 2, 30, 12, 0, 0};
    assert(vs_datetime_set(&invalid_time) == -EINVAL);
    invalid_time = (vs_datetime_t){2026, 12, 10, 24, 0, 0};
    assert(vs_datetime_set(&invalid_time) == -EINVAL);
#if defined(_WIN32)
    invalid_time = (vs_datetime_t){2026, 12, 10, 12, 0, 0};
    assert(vs_datetime_set(&invalid_time) == -ENOTSUP);
#endif
    assert(vs_signal_unsubscribe(handle) == 0);
    vs_deinit();
    assert(test_vehicle_callback == NULL);
    assert(vs_signal_read(VS_SIGNAL_SPEED, &value) == VS_SIGNAL_ERR_NOT_READY);
    assert(vs_init() == 0 && test_mw_init_calls == 2);
    assert(vs_signal_unsubscribe(handle) == VS_SIGNAL_ERR_NOT_FOUND);
    vs_deinit();
    puts("VS real facade + mock MW: PASS");
    return 0;
}
