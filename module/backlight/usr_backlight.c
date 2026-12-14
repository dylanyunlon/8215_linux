#include "hal_bl.h"
#include "mw_log.h"
#include "usr_backlight.h"
#include "osal.h"
#include <errno.h>
#include <stddef.h>

#if MW_BL_PWM_ENABLE

static const uint8_t level_percentages[] = {0, 60, 40, 20, 10, 1};
static int applied_percent = -1;
static int manual_percent = -1;
static int automatic_percent = -1;
static bool automatic;
static osal_mutex_t backlight_lock = OSAL_MUTEX_INIT;
static backlight_changed_cb_t change_callback;
static void *change_context;

void backlight_set_change_callback(backlight_changed_cb_t callback, void *context)
{
    osal_mutex_lock(&backlight_lock);
    change_callback = callback;
    change_context = context;
    osal_mutex_unlock(&backlight_lock);
}

/** 锁内仅提交变化提示；回调不得重入背光接口，注销可等待在途通知完成。 */
static void notify_changed(int previous_percent, bool previous_automatic)
{
    if ((previous_percent != applied_percent || previous_automatic != automatic) &&
        change_callback != NULL) {
        change_callback(change_context);
    }
}

static int apply_brightness(uint8_t percent)
{
    int result = hal_bl_set_brightness(percent);
    if (result == 0) applied_percent = percent;
    return result;
}

/** 手动写入成功后同时切换模式，并在锁内发出真实状态变化提示。 */
int backlight_set_manual_percent(uint8_t percent)
{
    if (percent > 100) {
        return -EINVAL;
    }
    osal_mutex_lock(&backlight_lock);
    int previous_percent = applied_percent;
    bool previous_automatic = automatic;
    int result = apply_brightness(percent);
    if (result == 0) {
        manual_percent = percent;
        automatic = false;
    }
    if (result == 0) {
        notify_changed(previous_percent, previous_automatic);
    }
    osal_mutex_unlock(&backlight_lock);
    return result;
}

int backlight_get_state(uint8_t *percent, bool *auto_enabled)
{
    if (!percent || !auto_enabled) return -EINVAL;
    osal_mutex_lock(&backlight_lock);
    int result = hal_bl_get_brightness(percent);
    if (result == 0) *auto_enabled = automatic;
    osal_mutex_unlock(&backlight_lock);
    return result;
}

/** 保留手动亮度以供退出自动模式恢复；硬件失败不切换已生效模式。 */
int backlight_set_auto(bool enabled)
{
    osal_mutex_lock(&backlight_lock);
    int previous_percent = applied_percent;
    bool previous_automatic = automatic;
    int result = 0;
    if (enabled != automatic) {
        if (enabled) {
            uint8_t current;
            result = hal_bl_get_brightness(&current);
            if (result == 0 && automatic_percent >= 0)
                result = apply_brightness((uint8_t)automatic_percent);
            if (result == 0) manual_percent = current;
        } else if (manual_percent >= 0) {
            result = apply_brightness((uint8_t)manual_percent);
        }
        if (result == 0) automatic = enabled;
    }
    if (result == 0) {
        notify_changed(previous_percent, previous_automatic);
    }
    osal_mutex_unlock(&backlight_lock);
    return result;
}

/** 接收传感器档位，只有自动模式实际输出变化才通知上层。 */
int backlight_apply_auto_level(uint8_t level)
{
    if (level < BACKLIGHT_LEVEL_1 || level > BACKLIGHT_LEVEL_5) {
        return -EINVAL;
    }
    osal_mutex_lock(&backlight_lock);
    int previous_percent = applied_percent;
    bool previous_automatic = automatic;
    automatic_percent = level_percentages[level];
    int result = 0;
    if (automatic && automatic_percent != applied_percent)
        result = apply_brightness((uint8_t)automatic_percent);
    if (result == 0) {
        notify_changed(previous_percent, previous_automatic);
    }
    osal_mutex_unlock(&backlight_lock);
    return result;
}

void set_backlight_level(uint8_t level)
{
    if (level >= BACKLIGHT_LEVEL_1 && level <= BACKLIGHT_LEVEL_5)
        (void)backlight_set_manual_percent(level_percentages[level]);
}

void set_backlight_percent(uint8_t percent)
{
    (void)backlight_set_manual_percent(percent);
}

void init_auto_backlight(uint8_t level)
{
    if (level == BACKLIGHT_LEVEL_AUTO) (void)backlight_set_auto(true);
    else set_backlight_level(level);
}

void init_backlight_pwm(void)
{
    set_backlight_percent(100);
}

#endif
