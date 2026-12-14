#include "mock_mw.h"
#include "../vehicle_services_mock.h"

#include <stddef.h>

int test_mw_init_result;
unsigned test_mw_init_calls;
bool test_param_ready;
bool test_param_io_ok = true;
vehicle_change_cb_t test_vehicle_callback;
static int32_t s_vehicle_values[VEH_DATA_END];
static uint8_t s_parameters[VS_TEST_PARAM_END] = {
    [USR_PARAM_MEDIA_VOLUME] = 50,
    [USR_PARAM_NAVIGATION_VOLUME] = 50,
    [USR_PARAM_CALL_VOLUME] = 50,
    [USR_PARAM_RING_VOLUME] = 50,
};
static int s_boot_state;
static int s_self_state;

int mw_init(void)
{
    ++test_mw_init_calls;
    return test_mw_init_result;
}

int32_t vehicle_get_data(veh_data_e id)
{
    return s_vehicle_values[id];
}

void vehicle_set_data(veh_data_e id, int32_t value)
{
    s_vehicle_values[id] = value;
    if (test_vehicle_callback != NULL) {
        test_vehicle_callback(id, value);
    }
}

void vehicle_param_set_change_cb(vehicle_change_cb_t callback)
{
    test_vehicle_callback = callback;
}

bool get_recovery_usr_param(void)
{
    return test_param_ready;
}

bool get_usr_param(usr_param_handle_e id, void *out)
{
    if (!test_param_io_ok) {
        return false;
    }
    *(uint8_t *)out = s_parameters[id];
    return true;
}

bool set_usr_param(usr_param_handle_e id, void *value)
{
    if (!test_param_io_ok) {
        return false;
    }
    s_parameters[id] = *(uint8_t *)value;
    return true;
}

const char *get_soc_version(void)
{
    return "host-test";
}

int set_key_event_cb(key_event_cb_t callback)
{
    (void)callback;
    return 0;
}

void set_boot_animation_status(animation_state_e state)
{
    s_boot_state = state;
}

animation_state_e get_boot_animation_status(void)
{
    return s_boot_state;
}

void set_check_self_state(check_self_state_e state)
{
    s_self_state = state;
}

check_self_state_e get_check_self_state(void)
{
    return s_self_state;
}

/** 此夹具只验证真实 MW 通路，显式禁用运行时车辆模拟源。 */
bool vs_mock_start(vs_mock_emit_fn emit)
{
    (void)emit;
    return false;
}

void vs_mock_stop(void)
{
}

bool vs_mock_get(vs_signal_e id, int32_t *out)
{
    (void)id;
    (void)out;
    return false;
}
