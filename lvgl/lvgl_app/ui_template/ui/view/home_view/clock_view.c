#include "clock_view.h"
#include "lvgl.h"
#include "ui_objects.h"
#include "ui_layout_page.h"
#include "definition.h"

void home_refresh_clock_min(int _min)
{
    UI_LAYOUT_BIND_VALID("home", min, "dashboard.clock.minute")

    lv_label_set_text_fmt(min, "%02d", _min);
}

void home_refresh_clock_hour(int _hour)
{
    UI_LAYOUT_BIND_VALID("home", hour, "dashboard.clock.hour")

    lv_label_set_text_fmt(hour, "%02d", _hour);
}

void home_refresh_clock_colon(bool visiable)
{
    UI_LAYOUT_BIND_VALID("home", colon, "dashboard.clock.colon")

    if (visiable)
        lv_obj_remove_flag(colon, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(colon, LV_OBJ_FLAG_HIDDEN);
}
