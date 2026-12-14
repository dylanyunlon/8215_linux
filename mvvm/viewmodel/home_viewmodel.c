#include "home_viewmodel.h"
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <events/vs_events.h>

static home_viewmodel_t *s_home_active;

static void home_navigation_read(home_viewmodel_t *vm)
{
    vm->navigation_valid = false;
    vm->navigation_distance[0] = '\0';
    if (!vm->navigation_active || vs_navigation_get(&vm->navigation) != 0)
        return;
    vm->navigation_valid = true;
    int32_t distance = vm->navigation.road_distance_m;
    if (distance <= 0 || distance == 65535)
        return;
    if (vm->unit == 1) {
        snprintf(vm->navigation_distance, sizeof(vm->navigation_distance), "%.1f mile",
                 distance * 0.000621371);
    } else if (distance > 1000) {
        snprintf(vm->navigation_distance, sizeof(vm->navigation_distance), "%d.%d km",
                 distance / 1000, distance % 1000 / 100);
    } else {
        snprintf(vm->navigation_distance, sizeof(vm->navigation_distance), "%d m", distance);
    }
}

static void home_navigation_deliver(void *context)
{
    (void)context;
    home_viewmodel_t *vm = s_home_active;
    if (!vm)
        return;
    home_navigation_read(vm);
    if (vm->changed)
        vm->changed(vm, vm->context);
}

int home_viewmodel_navigation_changed(void)
{
    return vs_events_post(home_navigation_deliver, NULL);
}

static const vs_signal_e s_home_signals[] = {
    VS_SIGNAL_CELLULAR_SIGNAL, VS_SIGNAL_GPS, VS_SIGNAL_BT_CONNECTED, VS_SIGNAL_HIGH_BEAM,
    VS_SIGNAL_TURN_LEFT, VS_SIGNAL_READY, VS_SIGNAL_TURN_RIGHT, VS_SIGNAL_AUTO_HEADLIGHT,
    VS_SIGNAL_ABS, VS_SIGNAL_ENGINE_FAULT, VS_SIGNAL_TCS_WARNING, VS_SIGNAL_BRAKE
};

static void home_model_changed(const vehicle_model_t *model, vehicle_model_change_t change,
                               vs_signal_e signal, void *context)
{
    home_viewmodel_t *vm = context;
    vm->unit = model->unit_valid ? model->unit : 0;
    double scale = vm->unit == 1 ? 0.621371 : 1.0;
    vm->speed = (int32_t)(model->signals[VS_SIGNAL_SPEED] * scale);
    if (vm->speed < 0)
        vm->speed = 0;
    vm->battery = model->signals[VS_SIGNAL_BATTERY];
    vm->odometer = model->signals[VS_SIGNAL_ODOMETER] * scale;
    vm->trip = model->signals[VS_SIGNAL_TRIP_A] * 100.0 * scale;
    vm->navigation_active = model->valid[VS_SIGNAL_EASY_NAV_ACTIVE] &&
                            model->signals[VS_SIGNAL_EASY_NAV_ACTIVE] != 0;
    if (change == VEHICLE_MODEL_UNIT ||
        (change == VEHICLE_MODEL_SIGNAL && signal == VS_SIGNAL_EASY_NAV_ACTIVE))
        home_navigation_read(vm);
    vm->clock = model->clock;
    vm->clock_valid = model->clock_valid;
    for (unsigned index = 0; index < sizeof(s_home_signals) / sizeof(s_home_signals[0]); ++index) {
        vs_signal_e id = s_home_signals[index];
        vm->signals[index] = model->valid[id] && model->signals[id] != 0;
    }
    if (vm->changed)
        vm->changed(vm, vm->context);
}

int home_viewmodel_start(home_viewmodel_t *vm, home_viewmodel_changed_t changed, void *context)
{
    if (!vm || !changed)
        return -EINVAL;
    if (vm->subscription)
        return -EALREADY;
    if (s_home_active)
        return -EBUSY;
    memset(vm, 0, sizeof(*vm));
    int result = vehicle_model_subscribe(home_model_changed, vm, &vm->subscription);
    if (result != 0)
        return result;
    s_home_active = vm;
    vm->changed = changed;
    vm->context = context;
    home_model_changed(vehicle_model_get(), VEHICLE_MODEL_UNIT, VS_SIGNAL_COUNT, vm);
    return 0;
}

void home_viewmodel_stop(home_viewmodel_t *vm)
{
    if (!vm)
        return;
    if (s_home_active == vm)
        s_home_active = NULL;
    if (vm->subscription)
        (void)vehicle_model_unsubscribe(vm->subscription);
    memset(vm, 0, sizeof(*vm));
}
