#ifndef __USR_BACKLIGHT_H__
#define __USR_BACKLIGHT_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "dev_config.h"

#if MW_BL_PWM_ENABLE

typedef enum {
    BACKLIGHT_LEVEL_AUTO = 0x00,  ///< 等级自动
    BACKLIGHT_LEVEL_1,
    BACKLIGHT_LEVEL_2,
    BACKLIGHT_LEVEL_3,
    BACKLIGHT_LEVEL_4,
    BACKLIGHT_LEVEL_5
} led_level_e;

/** 背光实际状态变化通知；在来源线程持有背光锁时调用。
 *  回调仅提交事件，禁止重入背光 API、阻塞或注册/注销自己；context 为借用指针。 */
typedef void (*backlight_changed_cb_t)(void *context);
/** 服务消费线程注册单个后端观察者；NULL 注销并等待在途回调完成。
 *  注册不补发，调用方须先注册再读取；context 须存活至注销返回。 */
void backlight_set_change_callback(backlight_changed_cb_t callback, void *context);

int backlight_set_manual_percent(uint8_t percent);
int backlight_get_state(uint8_t *percent, bool *auto_enabled);
int backlight_set_auto(bool enabled);
int backlight_apply_auto_level(uint8_t level);

void set_backlight_level(uint8_t level);

/**
 * @brief  按百分比设置背光亮度
 * @param  percent: 0~100（当前板通过PQ调节画面亮度，不关闭背光）
 * @return none
 */
void set_backlight_percent(uint8_t percent);

void init_backlight_pwm(void);

/**
 * @brief  init auto backlight
 * @param  level: backlight level
 * @return none
 */
void init_auto_backlight(uint8_t level);

#endif

#ifdef __cplusplus
}
#endif  //__cplusplus

#endif  // __USR_BACKLIGHT_H__
