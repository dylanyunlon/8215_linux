#include "logic.h"
#include "selfcheck.h"
#include "ui_template.h"
#include "home_view_interface.h"
#include "window_manager.h"
#include "button_manager.h"
#include "ui_feature_config.h"
#include "vehicle_services.h"
#include "mvvm/viewmodel/home_viewmodel.h"

static home_viewmodel_t s_home;

void global_refresh_mileage(void)
{
    if (!hcn_ui_template_home_layout_active())
        return;
    home_refresh_odo(s_home.odometer);
    home_refresh_trip(s_home.trip);
}

void global_refresh_unit(uint8_t unit)
{
    if (!hcn_ui_template_home_layout_active())
        return;
    home_refresh_mileage_unit(unit);
    home_refresh_electrical_unit(unit);
    home_refresh_unit(unit);
    global_refresh_mileage();
}

static void home_changed(const home_viewmodel_t *vm, void *context)
{
    (void)context;
    if (checkself_get_state() != CHECK_STATE_FINISHED ||
        !hcn_ui_template_home_layout_active() || WINDOW_MAIN != window_manager_get())
        return;
    global_refresh_unit((uint8_t)vm->unit);
    home_refresh_navigation(vm);
    home_refresh_speed(vm->speed);
    home_refresh_electrical(vm->battery);
    for (unsigned index = 0; index < ICON_SIGNAL_NUM_MAX; ++index)
        home_refresh_signal(index, vm->signals[index]);
    if (vm->clock_valid) {
        home_refresh_clock_min(vm->clock.minute);
        home_refresh_clock_hour(vm->clock.hour);
        home_refresh_clock_colon(true);
    }
}

void global_refresh_home(void)
{
    if (s_home.subscription)
        home_changed(&s_home, NULL);
}

static void home_bind_init(void)
{
    if (!s_home.subscription && home_viewmodel_start(&s_home, home_changed, NULL) != 0)
        LV_LOG_ERROR("home viewmodel subscription failed");
}

void home_logic_init(void)
{
    selfcheck_init();
    home_bind_init();
#if UI_BTN_MANAGER_ENABLE
    vs_key_cb_set(button_manager_event);
#endif
}
