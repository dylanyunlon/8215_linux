#include "signal_view.h"
#include "ui_layout_page.h"

static const char *const signal_bind_keys[ICON_SIGNAL_NUM_MAX] = {
    "status.gms",  "status.gps",   "status.bt",    "status.high_beam",
    "status.left", "status.ready", "status.right", "status.near_beam",
    "status.abs",  "status.ecu",   "status.tcs",   "status.brake",
};

static lv_obj_t *signal_widget(signal_e signal)
{
    if ((int)signal < 0 || (int)signal >= ICON_SIGNAL_NUM_MAX) {
        return NULL;
    }
    return ui_layout_page_bind_widget("home", signal_bind_keys[signal]);
}

void home_refresh_signal(signal_e icon, bool visible)
{
    lv_obj_t *widget = signal_widget(icon);

    if (widget == NULL) {
        return;
    }

    bool is_hidden = lv_obj_has_flag(widget, LV_OBJ_FLAG_HIDDEN);
    if (visible == !is_hidden) {
        return;
    }

    if (visible) {
        lv_obj_remove_flag(widget, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(widget, LV_OBJ_FLAG_HIDDEN);
    }
}

void home_refresh_GMS_level(gms_level_e level)
{
    char format[64];

    if (level > GMS_LEVEL_3) {
        return;
    }
    lv_obj_t *widget = signal_widget(ICON_GMS);
    if (widget == NULL) {
        return;
    }

    lv_snprintf(format, sizeof(format) - 1, "top_signal_%d_n", (int)level);
    lv_image_set_src(widget, format);
}

void home_refresh_signal_visible(bool visible)
{
    for (size_t i = 0; i < ICON_SIGNAL_NUM_MAX; i++) {
        lv_obj_t *widget = signal_widget((signal_e)i);
        if (widget == NULL) {
            continue;
        }
        if (visible) {
            lv_obj_remove_flag(widget, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(widget, LV_OBJ_FLAG_HIDDEN);
        }
    }
}
