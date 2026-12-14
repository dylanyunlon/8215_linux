
#include "vehicle_argument.h"
#include "vehicle_data.h"
#include "ui_feature_config.h"
#include "vehicle_services.h" /* ui 与中间件之间唯一的边界 */

///< false:参数未准备好 true:已准备好
bool vehicle_get_param_recovery()
{
    return vs_usr_param_ready();
}

///< 语言 0:中文 1:英文,预留位
uint8_t vehicle_get_param_language()
{
    int32_t value;
    if (vs_setting_read(VS_SETTING_LANGUAGE, &value) == VS_SETTING_OK)
        return value;
    return 0;
}

void vehicle_set_param_language(uint8_t value)
{
    (void)vs_setting_write(VS_SETTING_LANGUAGE, value);
    return;
}

///< 里程格式 0:公制 1：英制
uint8_t vehicle_get_param_unit()
{
    int32_t value;
    if (vs_setting_read(VS_SETTING_UNIT, &value) == VS_SETTING_OK)
        return value;
    return 0;
}

void vehicle_set_param_unit(uint8_t value)
{
    (void)vs_setting_write(VS_SETTING_UNIT, value);
    return;
}

//亮度等级 0:自动  1-5级
uint8_t vehicle_get_param_brightness()
{
    int32_t value;
    if (vs_setting_read(VS_SETTING_BRIGHTNESS, &value) == VS_SETTING_OK)
        return value;
    return 0;
}

void vehicle_set_param_brightness(uint8_t value)
{
    (void)vs_setting_write(VS_SETTING_BRIGHTNESS, value);
#if UI_BACKLIGHT_PWM_ENABLE
    vs_backlight_set(value);
#endif

    return;
}

//主题
uint8_t vehicle_get_param_display()
{
    int32_t value;
    if (vs_setting_read(VS_SETTING_THEME, &value) == VS_SETTING_OK)
        return value;
    return 0;
}

void vehicle_set_param_display(uint8_t value)
{
    (void)vs_setting_write(VS_SETTING_THEME, value);
    return;
}

//蓝牙开关
uint8_t vehicle_get_param_bluetooth()
{
    int32_t value;
    if (vs_setting_read(VS_SETTING_BLUETOOTH, &value) == VS_SETTING_OK)
        return value;
    return 0;
}

void vehicle_set_param_bluetooth(uint8_t value)
{
    (void)vs_setting_write(VS_SETTING_BLUETOOTH, value);
    return;
}
