/** 背光 HAL -- Linux 后端：backlight class sysfs（板级 ops 覆盖优先）
 *
 * 默认路径 /sys/class/backlight/soc:bkl/brightness（AC83xx 内核 ac83xx_bl
 * 驱动的 standard backlight class，max_brightness=100）。可经
 * hal_bl_linux_set_sysfs() 覆盖 -- 不同板/不同背光设备名时在 BSP 初始化处设置。
 * 每次 open/write/close：backlight sysfs 无状态、开销可忽略，不做缓存。
 */
#include "hal_bl.h"
#include <stdio.h>
#include <string.h>

#define BL_SYSFS_DEFAULT "/sys/class/backlight/soc:bkl/brightness"
#define BL_PATH_MAX 128

static const hal_bl_ops_t* s_board_ops = NULL;
static char s_sysfs_path[BL_PATH_MAX] = BL_SYSFS_DEFAULT;

void hal_bl_register_board(const hal_bl_ops_t* ops) { s_board_ops = ops; }

void hal_bl_linux_set_sysfs(const char* path) {
    if (path && strlen(path) < sizeof(s_sysfs_path))
        snprintf(s_sysfs_path, sizeof(s_sysfs_path), "%s", path);
}

static int bl_write(unsigned int v) {
    FILE* f = fopen(s_sysfs_path, "w");
    if (!f) return -1;
    int r = fprintf(f, "%u", v);
    fclose(f);
    return (r > 0) ? 0 : -1;
}

static int bl_read(unsigned int* v) {
    FILE* f = fopen(s_sysfs_path, "r");
    if (!f) return -1;
    int r = fscanf(f, "%u", v);
    fclose(f);
    return (r == 1) ? 0 : -1;
}

int hal_bl_set_brightness(uint8_t percent) {
    if (s_board_ops && s_board_ops->set) return s_board_ops->set(percent);
    if (percent > 100) percent = 100;
    return bl_write((unsigned int)percent);
}

int hal_bl_get_brightness(uint8_t* percent) {
    unsigned int v = 0;
    if (s_board_ops && s_board_ops->get) return s_board_ops->get(percent);
    if (!percent || bl_read(&v) != 0) return -1;
    *percent = (uint8_t)((v > 100u) ? 100u : v);
    return 0;
}