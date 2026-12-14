
#include <stddef.h>
#include <stdbool.h>
#include "vehicle_data.h"
#include "usr_utils.h"
#include "ui_feature_config.h"
#include "vehicle_services.h" /* ui 与中间件之间唯一的边界 */
// #include "common/version/hcn_version.h"
// #include "uart_communicate/hcn_uart_parse_cmd.h"

typedef struct {
    signal_e signal_lamp;
    vs_signal_e signal;
} Signal_Lamp_Mapping_t;

#define VEH_INVALID_VALUE INT32_MIN

static const Signal_Lamp_Mapping_t signalMaps[] = {
    {ICON_GMS, VS_SIGNAL_BT_PHONE_SIGNAL},
    {ICON_BT, VS_SIGNAL_BT_CONNECTED},
    {ICON_GPS, VS_SIGNAL_GPS},
    {ICON_HIGH_BEAM, VS_SIGNAL_HIGH_BEAM},
    {ICON_LEFT, VS_SIGNAL_TURN_LEFT},
    {ICON_READY, VS_SIGNAL_READY},
    {ICON_RIGHT, VS_SIGNAL_TURN_RIGHT},
    {ICON_AUTO_BEAM, VS_SIGNAL_AUTO_HEADLIGHT},
    {ICON_ECU, VS_SIGNAL_ENGINE_FAULT},
    {ICON_TCS, VS_SIGNAL_TCS_WARNING},
    {ICON_ABS, VS_SIGNAL_ABS},
    {ICON_BRAKE, VS_SIGNAL_BRAKE},
};

static const int drvModeMaps[] = {
    [0] = DRV_MODE_N,
    [1] = DRV_MODE_E,
    [2] = DRV_MODE_S,
};

int32_t vehicle_get_data_signal_lamp(signal_e lamp)
{
    int count = sizeof(signalMaps) / sizeof(Signal_Lamp_Mapping_t);
    for (size_t i = 0; i < count; i++) {
        if (signalMaps[i].signal_lamp == lamp) {
            return vs_signal_get(signalMaps[i].signal);
        }
    }
    return VEH_INVALID_VALUE;
}

int32_t vehicle_get_data_speed()
{
    int32_t speed = vs_signal_get(VS_SIGNAL_SPEED);
    return speed > SPEED_MAX ? SPEED_MAX : speed;
}

int32_t vehicle_get_data_rpm()
{
    int32_t rpm = vs_signal_get(VS_SIGNAL_RPM);
    return rpm > RPM_MAX ? RPM_MAX : rpm;
}

int32_t vehicle_get_data_gear()
{
    int32_t gear_id = vs_signal_get(VS_SIGNAL_GEAR);
    return (gear_id > GEAR_MAX) ? GEAR_N : gear_id;
}

int32_t vehicle_get_data_power()
{
    int32_t power = vs_signal_get(VS_SIGNAL_POWER);
    return power > POWER_MAX ? POWER_MAX : power;
}

int32_t vehicle_get_data_drv_mode()
{
    int32_t drv_mode = vs_signal_get(VS_SIGNAL_DRIVE_MODE);
    return drv_mode > DRV_MODE_S ? VEH_INVALID_VALUE : drvModeMaps[drv_mode];
}

int32_t vehicle_get_data_remain_battary()
{
    int32_t remain_battary = vs_signal_get(VS_SIGNAL_BATTERY);
    return remain_battary;
}

int32_t vehicle_get_data_easy_navi()
{
    int32_t easy_navi = vs_signal_get(VS_SIGNAL_EASY_NAV_ACTIVE);
    return easy_navi;
}

const char *veicle_get_data_version()
{
    return vs_soc_version();
}

int32_t vehicle_get_time_min()
{
    vs_datetime_t time;
    return vs_datetime_get(&time) == 0 ? time.minute : 0;
}

int32_t vehicle_get_time_hour()
{
    vs_datetime_t time;
    return vs_datetime_get(&time) == 0 ? time.hour : 0;
}

void vehicle_set_time(int32_t hour, int32_t min)
{
    vs_datetime_t time;
    if (vs_datetime_get(&time) != 0)
        return;
    time.hour = hour;
    time.minute = min;
    (void)vs_datetime_set(&time);
}

const char *vehicle_get_bluetooth_data()
{
#if UI_EASY_NAVI_ENABLE
    static char name[256];
    name[0] = '\0';
    (void)vs_navigation_device_name(name, sizeof(name));
    return name;
#else
    return " ";
#endif
}

////////////////////////////////////////////简易导航数据

bool vehicle_get_mirror_state()
{
    int32_t state = vs_signal_get(VS_SIGNAL_MIRROR_CONNECTED);
    return state ? true : false;
}

bool vehicle_get_mirror_url()
{
    int32_t state = vs_signal_get(VS_SIGNAL_MIRROR_URL_READY);
    return state ? true : false;
}

bool vehicle_get_mirror_navigation()
{
    int32_t state = vs_signal_get(VS_SIGNAL_EASY_NAV_ACTIVE);
    return state ? true : false;
}

/////< 0:not enter  1:enter ota page  2:exit ota page
void vehicle_set_ota_page_state(int32_t state)
{
    (void)vs_ota_page_set(state);
}

///< 0:not start  1:starting  2:Startup successful
int32_t vehicle_get_ota_state()
{
    int32_t ota_state = vs_signal_get(VS_SIGNAL_OTA_STATE);
    return ota_state;
}

////////////////////////////////////////////简易导航数据

#if 0 //暂未开启

//mode  0：day 1:night
int32_t vehicle_get_data_current_display() 
{
    int32_t value = vs_signal_get(VS_SIGNAL_DISPLAY_MODE);
    return ( value == 0 ) ? DIAPLAY_DAY_OPTION : DIAPLAY_NIGHT_OPTION ;
}

const char* veicle_get_data_mcu_ver()
{
    return get_mcu_version();
}

#endif
