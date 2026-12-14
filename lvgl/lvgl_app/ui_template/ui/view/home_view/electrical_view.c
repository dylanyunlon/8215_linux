
#include "electrical_view.h"
#include "lvgl.h"
#include "hcn_ui.h"
#include "ui_objects.h"
#include "ui_layout_page.h"
#include "vehicle_argument.h"

static uint32_t elec_current_value = 0;
static unit_e elec_current_unit = KM_H;


void home_refresh_electrical(int mileage)
{
    lv_color_t color_buff[] = {
        lv_color_hex(0x000000),
        lv_color_hex(0xff0000),
        lv_color_hex(0xffff00),
        lv_color_hex(0x00ff55),
    };

    UI_LAYOUT_BIND_VALID("home", electrical_bar, "dashboard.battery.bar")
    UI_LAYOUT_BIND_VALID("home", electrical_value, "dashboard.battery.value")
    UI_LAYOUT_BIND_VALID("home", electrical_percentage, "dashboard.battery.percent")

    mileage = (mileage > ELECTRI_MAX) ? ELECTRI_MAX : mileage;
    elec_current_value = mileage;
    float step = 100.0f / ELECTRI_MAX;
    int perent = (int)(step * mileage);

    fg_color _color = NONE;
    if (0 <= perent && perent <= 10)
        _color = RED;
    else if (10 < perent && perent <= 20)
        _color = YELLOW;
    else
        _color = GREEN;

    lv_obj_set_style_bg_color(electrical_bar, color_buff[_color], LV_PART_INDICATOR);

    lv_bar_set_value(electrical_bar, perent, LV_ANIM_OFF);

    lv_label_set_text_fmt(electrical_percentage, "%d%%", perent);

    uint32_t temp_value = mileage;

    if (MPH == elec_current_unit)
        temp_value *= KM_CONVERT_MILE;

    lv_label_set_text_fmt(electrical_value, "%ld", temp_value);

    return;
}

void home_refresh_electrical_unit(unit_e unit)
{
    elec_current_unit = unit;
    UI_LAYOUT_BIND_VALID("home", electrical_unit, "dashboard.battery.unit")
    UI_LAYOUT_BIND_VALID("home", electrical_value, "dashboard.battery.value")
    lv_label_set_text(electrical_unit, (unit == KM_H) ? "km" : "mile");

    uint32_t temp_value = elec_current_value;
    if (unit == MPH)
        temp_value *= KM_CONVERT_MILE;
    lv_label_set_text_fmt(electrical_value, "%ld", temp_value);

    return;
}
