#include <stdlib.h>
#include "hal_bl.h"
#include "mw_log.h"
#include "usr_backlight.h"

#if MW_BL_PWM_ENABLE

/* 背光等级 -> 亮度百分比 映射（保留原 duty 比例，自动调光不漂移） */
#define LEVEL_1_BRIGHTNESS (60)
#define LEVEL_2_BRIGHTNESS (40)
#define LEVEL_3_BRIGHTNESS (20)
#define LEVEL_4_BRIGHTNESS (10)
#define LEVEL_5_BRIGHTNESS (1)

typedef struct {
    uint32_t pre_led_value;
    uint32_t cur_led_value;
    uint32_t target_led_value;
    uint32_t inc_led_value;
} breath_bl_param_t;

static uint8_t led_level = 0;
static uint8_t auto_led_level = 0;
static uint8_t led_percent = 0; ///< 当前亮度百分比(0~100)
static breath_bl_param_t auto_backlight;

static uint32_t get_brightness_value(uint8_t level) {
    uint32_t value = LEVEL_1_BRIGHTNESS;
    switch (level) {
        case 1:
            value = LEVEL_1_BRIGHTNESS;
            break;
        case 2:
        case 3:
            value = LEVEL_3_BRIGHTNESS;
            break;
        case 4:
        case 5:
            value = LEVEL_5_BRIGHTNESS;
            break;
        default:
            break;
    }
    return value;
}

void set_backlight_level(uint8_t level) {
    if (level != led_level) {
        if (level >= BACKLIGHT_LEVEL_1 && level <= BACKLIGHT_LEVEL_5) {
            uint32_t brightness = LEVEL_3_BRIGHTNESS;
            switch (level) {
                case 1:
                    brightness = LEVEL_1_BRIGHTNESS;
                    break;
                case 2:
                    brightness = LEVEL_2_BRIGHTNESS;
                    break;
                case 3:
                    brightness = LEVEL_3_BRIGHTNESS;
                    break;
                case 4:
                    brightness = LEVEL_4_BRIGHTNESS;
                    break;
                case 5:
                    brightness = LEVEL_5_BRIGHTNESS;
                    break;
                default:
                    break;
            }

            hal_bl_set_brightness((uint8_t)brightness);
            auto_backlight.target_led_value = brightness;
            auto_backlight.cur_led_value = brightness;
            mw_log_info("Set backlight brightness:%lu\n", brightness);
            led_level = level;
        }
    }
}

void set_backlight_percent(uint8_t percent) {
    if (percent > 100) {
        percent = 100;
    }
    if (percent == led_percent) {
        return;
    }

    hal_bl_set_brightness(percent);

    auto_backlight.target_led_value = percent;
    auto_backlight.cur_led_value = percent;
    led_percent = percent;
    mw_log_info("Set backlight percent:%u", percent);
}

void init_auto_backlight(uint8_t level) {
    if (auto_led_level != level) {
        uint32_t brightness = get_brightness_value(level);
        hal_bl_set_brightness((uint8_t)brightness);
        auto_backlight.target_led_value = brightness;
        auto_backlight.cur_led_value = brightness;
        auto_led_level = level;
    }
}

void init_backlight_pwm(void) {
    hal_bl_set_brightness(100);
    led_percent = 100;
    mw_log_info("init backlight brightness:100\r\n");
}
#endif