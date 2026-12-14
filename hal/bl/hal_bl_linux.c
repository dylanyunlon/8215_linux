#include "hal_bl.h"
#include "hal_bl_internal.h"
#include <AtcDisplaySettings.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static const hal_bl_ops_t *s_board_ops;
static char s_sysfs_path[128];
static unsigned int s_minimum = 50;
static unsigned int s_maximum = 80;
static pthread_mutex_t brightness_lock = PTHREAD_MUTEX_INITIALIZER;

void hal_bl_register_board(const hal_bl_ops_t *ops)
{
    pthread_mutex_lock(&brightness_lock);
    s_board_ops = ops;
    pthread_mutex_unlock(&brightness_lock);
}

void hal_bl_linux_set_sysfs(const char *path)
{
    pthread_mutex_lock(&brightness_lock);
    if (path && strlen(path) < sizeof(s_sysfs_path))
        snprintf(s_sysfs_path, sizeof(s_sysfs_path), "%s", path);
    pthread_mutex_unlock(&brightness_lock);
}

int hal_bl_set_brightness_range(uint8_t minimum, uint8_t maximum)
{
    if (minimum >= maximum || maximum > 100) return -EINVAL;
    pthread_mutex_lock(&brightness_lock);
    s_minimum = minimum;
    s_maximum = maximum;
    pthread_mutex_unlock(&brightness_lock);
    return 0;
}

static int brightness_write(uint8_t percent)
{
    if (s_board_ops && s_board_ops->set) return s_board_ops->set(percent);
    if (s_sysfs_path[0]) {
        FILE *file = fopen(s_sysfs_path, "w");
        if (!file) return -errno;
        int result = fprintf(file, "%u", (unsigned int)percent) > 0 ? 0 : -EIO;
        if (fclose(file) != 0 && result == 0) result = -errno;
        return result;
    }
    int descriptor = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (descriptor < 0) return -errno;
    unsigned int value = percent * 65 / 100 + 15;
    int result = ioctl(descriptor, DISPLAY_SET_BRIGNTNESS, value) < 0 ? -errno : 0;
    if (close(descriptor) < 0 && result == 0) result = -errno;
    return result;
}

static int brightness_read(uint8_t *percent)
{
    if (s_board_ops && s_board_ops->get) return s_board_ops->get(percent);
    unsigned int value = 0;
    if (s_sysfs_path[0]) {
        FILE *file = fopen(s_sysfs_path, "r");
        if (!file) return -errno;
        int result = fscanf(file, "%u", &value) == 1 && value <= 100 ? 0 : -EIO;
        if (fclose(file) != 0 && result == 0) result = -errno;
        if (result == 0) *percent = (uint8_t)value;
        return result;
    }
    int descriptor = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (descriptor < 0) return -errno;
    int result = ioctl(descriptor, DISPLAY_GET_BRIGNTNESS, &value) < 0 ? -errno : 0;
    if (close(descriptor) < 0 && result == 0) result = -errno;
    if (result != 0) return result;
    if (value < 15 || value > 80) return -ERANGE;
    *percent = (uint8_t)(((value - 15) * 100 + 32) / 65);
    return 0;
}

int hal_bl_set_brightness(uint8_t percent)
{
    if (percent > 100) return -EINVAL;
    pthread_mutex_lock(&brightness_lock);
    uint8_t physical = (uint8_t)(s_minimum +
        (percent * (s_maximum - s_minimum) + 50) / 100);
    int result = brightness_write(physical);
    pthread_mutex_unlock(&brightness_lock);
    return result;
}

int hal_bl_get_brightness(uint8_t *percent)
{
    if (!percent) return -EINVAL;
    pthread_mutex_lock(&brightness_lock);
    uint8_t physical;
    int result = brightness_read(&physical);
    if (result == 0) {
        if (physical > 100) result = -ERANGE;
        else if (physical <= s_minimum) *percent = 0;
        else if (physical >= s_maximum) *percent = 100;
        else *percent = (uint8_t)(((physical - s_minimum) * 100 +
            (s_maximum - s_minimum) / 2) / (s_maximum - s_minimum));
    }
    pthread_mutex_unlock(&brightness_lock);
    return result;
}
