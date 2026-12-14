#include "statusbar_viewmodel.h"
#include "vehicle_services.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define STATUSBAR_SPEED_MAX_KMH 199
#define STATUSBAR_SIGNAL_LEVEL_MAX 4
#define STATUSBAR_KM_TO_MILE 0.62137f

static const vs_signal_e s_indicators[STATUSBAR_INDICATOR_COUNT] = {
    VS_SIGNAL_GPS,       VS_SIGNAL_BT_CONNECTED, VS_SIGNAL_HIGH_BEAM,      VS_SIGNAL_LOW_BEAM,
    VS_SIGNAL_TURN_LEFT, VS_SIGNAL_TURN_RIGHT,   VS_SIGNAL_AUTO_HEADLIGHT, VS_SIGNAL_BRAKE,
    VS_SIGNAL_POSITION_LIGHT, VS_SIGNAL_PARKING,
};

static void notify(statusbar_viewmodel_t *vm)
{
    if (vm->started && vm->dirty != 0 && vm->changed != NULL) {
        vm->changed(vm->context);
    }
}

static uint8_t display_level(int32_t level)
{
    if (level < 0) {
        return 0;
    }
    return (uint8_t)(level > STATUSBAR_SIGNAL_LEVEL_MAX ? STATUSBAR_SIGNAL_LEVEL_MAX : level);
}

static void update_speed(statusbar_viewmodel_t *vm)
{
    char value[sizeof(vm->speed_text)];
    int32_t speed = vm->model->signals[VS_SIGNAL_SPEED];
    bool imperial = vm->model->unit == 1;
    if (speed < 0) {
        speed = 0;
    } else if (speed > STATUSBAR_SPEED_MAX_KMH) {
        speed = STATUSBAR_SPEED_MAX_KMH;
    }
    if (imperial) {
        speed = (int32_t)(speed * STATUSBAR_KM_TO_MILE);
    }
    snprintf(value, sizeof(value), "%d%s", (int)speed, imperial ? "mph" : "km/h");
    if (strcmp(value, vm->speed_text) != 0) {
        memcpy(vm->speed_text, value, strlen(value) + 1);
        vm->dirty |= STATUSBAR_DIRTY_SPEED;
    }
}

/** 服务事件先更新原始 Model，再只重算受影响的展示属性。 */
static void signal_changed(vs_signal_e signal, int32_t value, void *context)
{
    statusbar_viewmodel_t *vm = context;
    for (size_t index = 0; index < STATUSBAR_INDICATOR_COUNT; ++index) {
        if (s_indicators[index] == signal) {
            bool visible = value != 0 && value != INT32_MIN;
            if (vm->indicators[index] != visible) {
                vm->indicators[index] = visible;
                vm->dirty |= 1u << index;
            }
            notify(vm);
            return;
        }
    }
    if (signal == VS_SIGNAL_READY) {
        bool ready = value != 0 && value != INT32_MIN;
        if (vm->ready != ready) {
            vm->ready = ready;
            vm->dirty |= STATUSBAR_DIRTY_CENTER;
        }
    } else if (signal == VS_SIGNAL_SPEED) {
        update_speed(vm);
    } else if (signal == VS_SIGNAL_CELLULAR_SIGNAL) {
        uint8_t level = display_level(value);
        if (vm->cellular_level != level) {
            vm->cellular_level = level;
            vm->dirty |= STATUSBAR_DIRTY_CELLULAR;
        }
    } else if (signal == VS_SIGNAL_WIFI) {
        uint8_t level = display_level(value);
        if (vm->wifi_level != level) {
            vm->wifi_level = level;
            vm->dirty |= STATUSBAR_DIRTY_WIFI;
        }
    }
    notify(vm);
}

static void setting_changed(vs_setting_e key, int32_t value, void *context)
{
    statusbar_viewmodel_t *vm = context;
    (void)key;
    (void)value;
    update_speed(vm);
    notify(vm);
}

static void clock_changed(const vs_datetime_t *value, void *context)
{
    statusbar_viewmodel_t *vm = context;
    char text[sizeof(vm->clock_text)];
    snprintf(text, sizeof(text), "%02d:%02d", (int)value->hour, (int)value->minute);
    if (strcmp(text, vm->clock_text) != 0) {
        memcpy(vm->clock_text, text, sizeof(text));
        vm->dirty |= STATUSBAR_DIRTY_CLOCK;
    }
    notify(vm);
}

void statusbar_viewmodel_init(statusbar_viewmodel_t *vm)
{
    memset(vm, 0, sizeof(*vm));
    vm->dirty = STATUSBAR_DIRTY_ALL;
}

/** 共享 Model 先提交实际数据，页面 VM 只更新依赖该数据的展示属性。 */
static void model_changed(const vehicle_model_t *model, vehicle_model_change_t change,
                          vs_signal_e signal, void *context)
{
    statusbar_viewmodel_t *vm = context;
    if (change == VEHICLE_MODEL_SIGNAL) {
        signal_changed(signal, model->signals[signal], vm);
    } else if (change == VEHICLE_MODEL_UNIT) {
        setting_changed(VS_SETTING_UNIT, model->unit, vm);
    } else if (change == VEHICLE_MODEL_CLOCK) {
        clock_changed(&model->clock, vm);
    }
}

int statusbar_viewmodel_start(statusbar_viewmodel_t *vm, statusbar_changed_cb_t changed,
                              void *context)
{
    if (vm->started) {
        return -EALREADY;
    }
    int result = vehicle_model_subscribe(model_changed, vm, &vm->model_subscription);
    if (result != 0) {
        return result;
    }
    vm->model = vehicle_model_get();
    for (unsigned index = 0; index < VS_SIGNAL_COUNT; ++index) {
        if (vm->model->valid[index]) {
            signal_changed((vs_signal_e)index, vm->model->signals[index], vm);
        }
    }
    update_speed(vm);
    if (vm->model->clock_valid) {
        clock_changed(&vm->model->clock, vm);
    }
    vm->dirty = STATUSBAR_DIRTY_ALL;
    vm->changed = changed;
    vm->context = context;
    vm->started = true;
    return 0;
}

void statusbar_viewmodel_stop(statusbar_viewmodel_t *vm)
{
    vm->started = false;
    vm->changed = NULL;
    vm->context = NULL;
    if (vm->model_subscription != 0) {
        (void)vehicle_model_unsubscribe(vm->model_subscription);
        vm->model_subscription = 0;
    }
    vm->model = NULL;
}

uint32_t statusbar_viewmodel_take_dirty(statusbar_viewmodel_t *vm)
{
    uint32_t dirty = vm->dirty;
    vm->dirty = 0;
    return dirty;
}

void statusbar_viewmodel_set_speed_visible(statusbar_viewmodel_t *vm, bool visible)
{
    if (vm->show_speed != visible) {
        vm->show_speed = visible;
        vm->dirty |= STATUSBAR_DIRTY_CENTER;
        notify(vm);
    }
}
