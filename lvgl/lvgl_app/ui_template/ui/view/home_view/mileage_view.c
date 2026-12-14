#include "mileage_view.h"
#include "lvgl.h"
#include "hcn_ui.h"
#include "ui_layout_page.h"

void home_refresh_trip(double trip)
{
    UI_LAYOUT_BIND_VALID("home", trip_label, "dashboard.trip.value")

    char mileage_value_str[16] = " ";

    double trip_km = trip / 1000.0;
    double truncated = (int)(trip_km * 10) / 10.0;

    snprintf(mileage_value_str, sizeof(mileage_value_str), "%.1f", truncated);
    lv_label_set_text(trip_label, mileage_value_str);

    return;
}

void home_refresh_odo(double odo)
{
    UI_LAYOUT_BIND_VALID("home", odo_label, "dashboard.odo.value")

    char mileage_value_str[16] = " ";
    lv_snprintf(mileage_value_str, sizeof(mileage_value_str), "%d", (int)(odo / 1000));

    lv_label_set_text(odo_label, mileage_value_str);

    return;
}

void home_refresh_mileage_unit(unit_e unit)
{
    UI_LAYOUT_BIND_VALID("home", odo_unit, "dashboard.odo.unit")
    UI_LAYOUT_BIND_VALID("home", trip_unit, "dashboard.trip.unit")
    lv_label_set_text(odo_unit, (unit == KM_H) ? "km" : "mile");
    lv_label_set_text(trip_unit, (unit == KM_H) ? "km" : "mile");
    return;
}
