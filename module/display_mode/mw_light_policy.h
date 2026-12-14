#ifndef MW_LIGHT_POLICY_H
#define MW_LIGHT_POLICY_H

#include <stdbool.h>
#include <stdint.h>
#include "dev_config.h"

#define MW_LIGHT_WINDOW_SIZE 5
#define MW_LIGHT_RAW_MAX 4095
#define MW_LIGHT_MODE_UNKNOWN 255

#if MW_LIGHT_VERY_DARK_MAX < 0 || \
    MW_LIGHT_VERY_DARK_MAX >= MW_LIGHT_DARK_MAX || \
    MW_LIGHT_DARK_MAX >= MW_LIGHT_NORMAL_MAX || \
    MW_LIGHT_NORMAL_MAX >= MW_LIGHT_BRIGHT_MAX || \
    MW_LIGHT_BRIGHT_MAX >= MW_LIGHT_RAW_MAX
#error Invalid light level thresholds
#endif
#if MW_LIGHT_NIGHT_MAX >= MW_LIGHT_DAY_MIN || \
    MW_LIGHT_NIGHT_MAX < 0 || MW_LIGHT_DAY_MIN > MW_LIGHT_RAW_MAX
#error Invalid light day/night hysteresis
#endif
#if MW_LIGHT_SAMPLE_MS < 200 || MW_LIGHT_LEVEL_HYSTERESIS < 0
#error Invalid light sampling configuration
#endif

typedef enum {
    LIGHT_LEVEL_UNKNOWN = 0,
    LIGHT_LEVEL_VERY_DARK,
    LIGHT_LEVEL_DARK,
    LIGHT_LEVEL_NORMAL,
    LIGHT_LEVEL_BRIGHT,
    LIGHT_LEVEL_VERY_BRIGHT
} mw_light_level_e;

typedef struct {
    uint16_t values[MW_LIGHT_WINDOW_SIZE];
    uint8_t count;
    uint8_t index;
    uint8_t level;
    uint8_t auto_mode;
    uint8_t pending_mode;
    uint16_t raw;
    bool valid;
    uint64_t pending_since;
} mw_light_policy_t;

static inline uint8_t mw_light_classify(unsigned int raw) {
    if (raw > MW_LIGHT_RAW_MAX) return LIGHT_LEVEL_UNKNOWN;
    if (raw <= MW_LIGHT_VERY_DARK_MAX) return LIGHT_LEVEL_VERY_DARK;
    if (raw <= MW_LIGHT_DARK_MAX) return LIGHT_LEVEL_DARK;
    if (raw <= MW_LIGHT_NORMAL_MAX) return LIGHT_LEVEL_NORMAL;
    if (raw <= MW_LIGHT_BRIGHT_MAX) return LIGHT_LEVEL_BRIGHT;
    return LIGHT_LEVEL_VERY_BRIGHT;
}

static inline unsigned int mw_light_upper_bound(uint8_t level) {
    static const unsigned int bounds[] = {
        0, MW_LIGHT_VERY_DARK_MAX, MW_LIGHT_DARK_MAX,
        MW_LIGHT_NORMAL_MAX, MW_LIGHT_BRIGHT_MAX, MW_LIGHT_RAW_MAX
    };
    return level <= LIGHT_LEVEL_VERY_BRIGHT ? bounds[level] : 0;
}

static inline uint8_t mw_light_backlight_level(uint8_t level) {
    if (level < LIGHT_LEVEL_VERY_DARK || level > LIGHT_LEVEL_VERY_BRIGHT)
        return 0;
    return 6 - level;
}

static inline uint8_t mw_light_brightness_percent(uint8_t level) {
    static const uint8_t percentages[] = { 0, 1, 10, 20, 40, 60 };
    return level <= LIGHT_LEVEL_VERY_BRIGHT ? percentages[level] : 0;
}

static inline const char* mw_light_level_name(uint8_t level) {
    static const char* const names[] = {
        "UNKNOWN", "VERY_DARK", "DARK", "NORMAL", "BRIGHT", "VERY_BRIGHT"
    };
    return level <= LIGHT_LEVEL_VERY_BRIGHT ? names[level] : names[0];
}

static inline void mw_light_policy_init(mw_light_policy_t* policy) {
    mw_light_policy_t empty = {0};
    *policy = empty;
    policy->auto_mode = MW_LIGHT_MODE_UNKNOWN;
    policy->pending_mode = MW_LIGHT_MODE_UNKNOWN;
}

static inline void mw_light_policy_update(mw_light_policy_t* policy,
                                         int raw, uint64_t now_ms) {
    if (raw < 0 || raw > MW_LIGHT_RAW_MAX) {
        policy->valid = false;
        policy->count = 0;
        policy->index = 0;
        policy->pending_mode = MW_LIGHT_MODE_UNKNOWN;
        return;
    }
    policy->valid = true;
    policy->raw = (uint16_t)raw;
    policy->values[policy->index] = (uint16_t)raw;
    policy->index = (policy->index + 1) % MW_LIGHT_WINDOW_SIZE;
    if (policy->count < MW_LIGHT_WINDOW_SIZE) policy->count++;
    if (policy->count < MW_LIGHT_WINDOW_SIZE) return;

    uint8_t candidate = mw_light_classify(policy->values[0]);
    bool stable = true;
    bool past_hysteresis = true;
    for (unsigned int index = 0; index < MW_LIGHT_WINDOW_SIZE; index++) {
        unsigned int value = policy->values[index];
        if (mw_light_classify(value) != candidate) stable = false;
        if (policy->level != LIGHT_LEVEL_UNKNOWN && candidate > policy->level &&
            value <= mw_light_upper_bound(policy->level) + MW_LIGHT_LEVEL_HYSTERESIS)
            past_hysteresis = false;
        if (policy->level != LIGHT_LEVEL_UNKNOWN && candidate < policy->level &&
            (int)value > (int)mw_light_upper_bound(policy->level - 1) -
                         MW_LIGHT_LEVEL_HYSTERESIS)
            past_hysteresis = false;
    }
    if (stable && (policy->level == LIGHT_LEVEL_UNKNOWN || past_hysteresis))
        policy->level = candidate;

    uint8_t target = MW_LIGHT_MODE_UNKNOWN;
    for (unsigned int index = 0; index < MW_LIGHT_WINDOW_SIZE; index++) {
        unsigned int value = policy->values[index];
        uint8_t sample_mode = policy->auto_mode;
        if (value <= MW_LIGHT_NIGHT_MAX) sample_mode = 1;
        else if (value >= MW_LIGHT_DAY_MIN) sample_mode = 0;
        else if (sample_mode == MW_LIGHT_MODE_UNKNOWN)
            sample_mode = value <= MW_LIGHT_DARK_MAX ? 1 : 0;
        if (index == 0) target = sample_mode;
        else if (sample_mode != target) {
            policy->pending_mode = MW_LIGHT_MODE_UNKNOWN;
            return;
        }
    }
    if (target == policy->auto_mode) {
        policy->pending_mode = MW_LIGHT_MODE_UNKNOWN;
        return;
    }
    if (policy->pending_mode != target) {
        policy->pending_mode = target;
        policy->pending_since = now_ms;
    } else if (now_ms - policy->pending_since >= MW_LIGHT_MODE_HOLD_MS) {
        policy->auto_mode = target;
        policy->pending_mode = MW_LIGHT_MODE_UNKNOWN;
    }
}

#endif
