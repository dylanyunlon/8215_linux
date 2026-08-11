#ifndef __GPIO_LIGHT_H__
#define __GPIO_LIGHT_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdio.h>
#include "dev_config.h"

#if GPIO_LIGHT_ENABLE

#define GPIO_FILTER_ENABLE

typedef enum {
    FRAME_LIGHT_OFF,
    FRAME_LIGHT_ON,
} led_state_e;

int light_gpio_init(void);

/**
 * @brief 休眠前停止 light gpio 轮询: 删除采集线程
 *        IGN_ON 唤醒走 rt_hw_cpu_reset, 重启后 light_gpio_init 会重新拉起
 * @return 无
 */
void light_gpio_sleep(void);

#endif

#ifdef __cplusplus
}
#endif //__cplusplus

#endif // __GPIO_LIGHT_H__