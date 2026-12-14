#include <stdbool.h>
#include "mw_display_mode.h"
#include "mw_light_sensor.h"
#include "set_param.h"
#include "vehicle_param.h"
#include "dev_state.h"
#include "mw_log.h"
#include "mw_modules.h"
#include "osal.h"
#if MW_BL_PWM_ENABLE
#include "usr_backlight.h"
#endif

#if MW_LIGHT_SENSOR_ENABLE

#define DISPLAY_MODE_PERIOD 50

static mw_light_policy_t policy;
static uint8_t current_display_mode = MW_LIGHT_MODE_UNKNOWN;
static uint8_t selected_theme_mode = MW_LIGHT_MODE_UNKNOWN;
static uint8_t last_headlight = MW_LIGHT_MODE_UNKNOWN;
static volatile bool s_running = false;
static osal_sem_t* s_done = NULL;
static osal_mutex_t status_lock = OSAL_MUTEX_INIT;
static mw_light_status_t light_status = {
    .auto_mode = MW_LIGHT_MODE_UNKNOWN,
    .display_mode = MW_LIGHT_MODE_UNKNOWN
};

static int display_mode_self_check(void) { return s_running ? 0 : -1; }

int display_mode_get_light_status(mw_light_status_t* status) {
    if (!status) return -1;
    osal_mutex_lock(&status_lock);
    *status = light_status;
    osal_mutex_unlock(&status_lock);
    return 0;
}

static void publish_light_status(void) {
    mw_light_status_t status = {
        .valid = policy.valid,
        .raw = policy.raw,
        .level = policy.level,
        .auto_mode = policy.auto_mode,
        .display_mode = current_display_mode,
        .suggested_backlight_level = mw_light_backlight_level(policy.level),
        .suggested_brightness_percent = mw_light_brightness_percent(policy.level)
    };
    osal_mutex_lock(&status_lock);
    light_status = status;
    osal_mutex_unlock(&status_lock);
}

#if MW_BL_PWM_ENABLE
static void check_auto_backlight_level(void) {
    if (!policy.valid || policy.level == LIGHT_LEVEL_UNKNOWN ||
        !get_recovery_usr_param())
        return;
    int result = backlight_apply_auto_level(mw_light_backlight_level(policy.level));
    if (result != 0) mw_log_error("Automatic brightness update failed: %d\n", result);
}
#endif

static void check_auto_headlight(void) {
    if (!policy.valid || policy.auto_mode == MW_LIGHT_MODE_UNKNOWN) return;
    uint8_t enabled = policy.auto_mode == NIGHT_MODE;
    if (enabled != last_headlight) {
        vehicle_set_data(VEH_AUTO_HEADLIGH, enabled);
        last_headlight = enabled;
    }
}

static const char* display_mode_name(uint8_t mode) {
    if (mode == DAY_MODE) return "DAY";
    if (mode == NIGHT_MODE) return "NIGHT";
    if (mode == AUTO_MODE) return "AUTO";
    return "UNKNOWN";
}

static void check_display_mode(void) {
    uint8_t selection;
    selected_theme_mode = MW_LIGHT_MODE_UNKNOWN;
    if (!get_recovery_usr_param() || !get_usr_param(USR_PARAM_THEME, &selection))
        return;
    selected_theme_mode = selection;
    uint8_t target = selection;
    if (selection == AUTO_MODE) {
        if (!policy.valid || policy.auto_mode == MW_LIGHT_MODE_UNKNOWN) return;
        target = policy.auto_mode;
    }
    if (target != DAY_MODE && target != NIGHT_MODE) return;
    if (current_display_mode != target) {
        current_display_mode = target;
        vehicle_set_data(VEH_CUR_DISPALY_MODE, target);
        mw_log_info("Current display mode: %s %u\n",
                    target == DAY_MODE ? "Day" : "Night", (unsigned)target);
    }
}

static void check_light_sensor(uint64_t now_ms) {
    uint8_t previous_level = policy.level;
    uint8_t previous_auto = policy.auto_mode;
    uint8_t previous_display = current_display_mode;
    uint8_t previous_selection = selected_theme_mode;
    bool previous_valid = policy.valid;
    int raw = light_sensor_read();
    mw_light_policy_update(&policy, raw, now_ms);
    check_display_mode();
#if MW_BL_PWM_ENABLE
    check_auto_backlight_level();
#endif
    check_auto_headlight();
    publish_light_status();
    if (previous_level != policy.level || previous_auto != policy.auto_mode ||
        previous_display != current_display_mode ||
        previous_selection != selected_theme_mode || previous_valid != policy.valid) {
        mw_log_info("[light] t_ms=%llu raw=%u valid=%u level=%s(%u) backlight=%u percent=%u theme_setting=%s(%u) auto_mode=%s(%u) display_mode=%s(%u)\n",
                    (unsigned long long)now_ms, (unsigned)policy.raw,
                    (unsigned)policy.valid, mw_light_level_name(policy.level),
                    (unsigned)policy.level,
                    (unsigned)mw_light_backlight_level(policy.level),
                    (unsigned)mw_light_brightness_percent(policy.level),
                    display_mode_name(selected_theme_mode), (unsigned)selected_theme_mode,
                    display_mode_name(policy.auto_mode), (unsigned)policy.auto_mode,
                    display_mode_name(current_display_mode), (unsigned)current_display_mode);
    }
    if (!policy.valid && previous_valid)
        mw_log_warn("[light] read failed; retaining published light level and mode\n");
}

static void* display_mode_thread(void* arg) {
    (void)arg;
    uint64_t last_sample = osal_tick_ms();
    bool first = true;
    while (s_running) {
        uint64_t now = osal_tick_ms();
        if (first || now - last_sample >= MW_LIGHT_SAMPLE_MS) {
            first = false;
            last_sample = now;
            check_light_sensor(now);
        }
        osal_delay_ms(DISPLAY_MODE_PERIOD);
    }
    if (s_done) osal_sem_post(s_done);
    return NULL;
}

int display_mode_init(void) {
    if (s_running) return 0;
    if (s_done) return -1;
    (void)light_sensor_init();
    mw_light_policy_init(&policy);
    current_display_mode = MW_LIGHT_MODE_UNKNOWN;
    selected_theme_mode = MW_LIGHT_MODE_UNKNOWN;
    last_headlight = MW_LIGHT_MODE_UNKNOWN;
    publish_light_status();
    s_done = osal_sem_create(0, 1);
    if (!s_done) return -1;
    s_running = true;
    if (osal_thread_create(NULL, "display_mode", display_mode_thread, NULL,
                           0, 0) != OSAL_OK) {
        s_running = false;
        osal_sem_delete(s_done);
        s_done = NULL;
        return -1;
    }
    mw_module_register_check(MW_MOD_DISPLAY_MODE, display_mode_self_check);
    mw_log_info("display mode init success\n");
    return 0;
}

void display_mode_sleep(void) {
    if (!s_running) return;
    s_running = false;
    if (s_done) {
        if (osal_sem_timedwait(s_done, 1000) != OSAL_OK) {
            mw_log_error("display mode stop timed out\n");
            return;
        }
        osal_sem_delete(s_done);
        s_done = NULL;
    }
    policy.valid = false;
    publish_light_status();
    mw_log_info("display mode sleep: judge thread stopped\n");
}

#endif
