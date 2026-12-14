#ifndef VS_TEST_MOCK_MW_H
#define VS_TEST_MOCK_MW_H

#include <stdbool.h>
#include <stdint.h>

#define MW_MSG_MANAGE_ENABLE 0
#define MW_LIGHT_SENSOR_ENABLE 0
#define MW_BL_PWM_ENABLE 0
#define MW_ARM2_COM_ENABLE 0

/** 测试中间件采用独立编号，防止把公共 VS 枚举直接当作底层 ID 使用。 */
typedef enum {
    VS_TEST_VEHICLE_BASE = 99,
#define VS_SIGNAL_MAP(symbol, middleware) middleware,
#include "../../signal/vs_signal_mw.def"
#undef VS_SIGNAL_MAP
    VEH_DATA_END
} veh_data_e;

typedef enum {
    USR_PARAM_LANGUAGE = 50,
    USR_PARAM_MILE_FORMAT,
    USR_PARAM_BRIGHTNESS_LEVEL,
    USR_PARAM_THEME,
    USR_PARAM_BT_SWITCH,
    USR_PARAM_MEDIA_VOLUME,
    USR_PARAM_NAVIGATION_VOLUME,
    USR_PARAM_CALL_VOLUME,
    USR_PARAM_RING_VOLUME,
    VS_TEST_PARAM_END
} usr_param_handle_e;

typedef int animation_state_e;
typedef int check_self_state_e;
typedef void (*vehicle_change_cb_t)(veh_data_e id, int32_t value);
typedef void (*key_event_cb_t)(uint8_t event);

int mw_init(void);
int32_t vehicle_get_data(veh_data_e id);
void vehicle_set_data(veh_data_e id, int32_t value);
void vehicle_param_set_change_cb(vehicle_change_cb_t callback);
bool get_recovery_usr_param(void);
bool get_usr_param(usr_param_handle_e id, void *out);
bool set_usr_param(usr_param_handle_e id, void *value);
const char *get_soc_version(void);
int set_key_event_cb(key_event_cb_t callback);
void set_boot_animation_status(animation_state_e state);
animation_state_e get_boot_animation_status(void);
void set_check_self_state(check_self_state_e state);
check_self_state_e get_check_self_state(void);

/** 测试控制状态；仅在单个 host test 进程内持有，不属于生产接口。 */
extern int test_mw_init_result;
extern unsigned test_mw_init_calls;
extern bool test_param_ready;
extern bool test_param_io_ok;
extern vehicle_change_cb_t test_vehicle_callback;

#endif
