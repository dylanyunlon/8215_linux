#include "hal_adc.h"
#include "dev_config.h"
#include <stdio.h>
#include <stdbool.h>

#define IIO_DEV_ROOT "/sys/bus/iio/devices"

static const char* s_dev = "iio:device0";
static hal_adc_read_fn s_board_fn = NULL;

void hal_adc_linux_set_device(const char* name) {
    if (name && name[0]) s_dev = name;
}

void hal_adc_register_board(hal_adc_read_fn fn) { s_board_fn = fn; }

int hal_adc_read(uint8_t channel) {
    if (s_board_fn) return s_board_fn(channel);

    char path[192];
    bool light_channel = MW_LIGHT_SENSOR_ENABLE && channel == MW_LIGHT_ADC_CHANNEL;
    if (light_channel) {
        snprintf(path, sizeof(path), "%s", MW_LIGHT_SYSFS_PATH);
    } else {
        snprintf(path, sizeof(path), "%s/%s/in_voltage%u_raw", IIO_DEV_ROOT,
                 s_dev, (unsigned)channel);
    }
    FILE* file = fopen(path, "r");
    if (!file) return -1;
    int value = -1;
    int parsed = fscanf(file, "%d", &value);
    fclose(file);
    if (parsed != 1 || value < 0 || (light_channel && value > 4095)) return -1;
    return value;
}
