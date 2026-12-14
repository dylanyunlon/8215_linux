#ifndef __MW_DISPLAY_MODE_H__
#define __MW_DISPLAY_MODE_H__
#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>
#include "dev_config.h"
#include "mw_light_policy.h"

typedef enum {
    DAY_MODE = 0,
    NIGHT_MODE = 1,
    AUTO_MODE = 2
} display_mode_e;

typedef struct {
    bool valid;
    uint16_t raw;
    uint8_t level;
    uint8_t auto_mode;
    uint8_t display_mode;
    uint8_t suggested_backlight_level;
    uint8_t suggested_brightness_percent;
} mw_light_status_t;

#if MW_LIGHT_SENSOR_ENABLE
int display_mode_init(void);
void display_mode_sleep(void);
int display_mode_get_light_status(mw_light_status_t* status);
#endif

#ifdef __cplusplus
}
#endif
#endif
