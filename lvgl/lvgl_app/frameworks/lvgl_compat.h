#ifndef HCN_DEVICE_LVGL_COMPAT_H
#define HCN_DEVICE_LVGL_COMPAT_H

#include "lvgl.h"

#if LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR < 6
static inline void lv_obj_set_hidden(lv_obj_t *obj, bool hidden)
{
    if (hidden)
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static inline void lv_obj_set_clickable(lv_obj_t *obj, bool clickable)
{
    if (clickable)
        lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    else
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
}
#endif

#endif
