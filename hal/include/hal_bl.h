#ifndef __HAL_BL_H__
#define __HAL_BL_H__

/**
 * @file hal_bl.h
 * @brief 极简背光 HAL -- 亮度百分比(0~100), Linux 后端 = backlight class sysfs
 *
 * 设计原则(同 hal_wdg.h / hal_pwm.h)：接口极简、返回值直接可用、以亮度百分比
 * 为唯一原语, 上层(usr_backlight)依等级映射表换算, 不透出硬件细节。
 *
 *   - hal_bl_set_brightness(percent)  0=熄, 100=最亮
 *   - hal_bl_get_brightness(&percent) 回读当前亮度
 *
 * 后端策略（板级回调优先，同 hal_wdg/hal_pwm 模式）：
 *   - Linux     : 默认写 /sys/class/backlight/soc:bkl/brightness（可
 *                 hal_bl_linux_set_sysfs() 覆盖路径）。AC83xx 背光走内核
 *                 ac83xx_bl 驱动的 standard backlight class, 无用户态 pwm sysfs
 *   - RT-Thread : 板级操作表（BSP 桥接）
 *   - FreeRTOS  : 板级操作表（BSP 桥接）仅板级 ops
 *
 * 与 OSAL 解耦：本层只依赖 <stdint.h>/<stddef.h>，不包含任何 OS 头文件。
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h> /* NULL */

/** 板级背光操作表（覆盖默认后端路径） */
typedef struct {
    int (*set)(uint8_t percent);  /**< 设置亮度 0~100；返回 0 成功 */
    int (*get)(uint8_t *percent); /**< 回读亮度；返回 0 成功 */
} hal_bl_ops_t;

/** 设置背光亮度百分比（0=熄灭, 100=最亮）。返回 0 成功。 */
int hal_bl_set_brightness(uint8_t percent);

/** 回读当前亮度百分比（未注册/后端不支持返回 -1）。 */
int hal_bl_get_brightness(uint8_t *percent);

/** 板级操作表注册（hal_bsp_register 聚合调用，亦可直接用；传 NULL 恢复默认） */
void hal_bl_register_board(const hal_bl_ops_t *ops);

/** 仅 Linux 后端：覆盖默认 sysfs 路径（默认 /sys/class/backlight/soc:bkl/brightness） */
void hal_bl_linux_set_sysfs(const char *path);

#ifdef __cplusplus
}
#endif
#endif /* __HAL_BL_H__ */