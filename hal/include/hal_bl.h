#ifndef __HAL_BL_H__
#define __HAL_BL_H__

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int (*set)(uint8_t percent);
    int (*get)(uint8_t *percent);
} hal_bl_ops_t;

int hal_bl_set_brightness(uint8_t percent);
int hal_bl_get_brightness(uint8_t *percent);
void hal_bl_register_board(const hal_bl_ops_t *ops);
void hal_bl_linux_set_sysfs(const char *path);

#ifdef __cplusplus
}
#endif

#endif
