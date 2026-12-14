#include "easy_navi_view.h"
#include "hcn_ui.h"
#include "animation_ctrl.h"
#include "ui_layout_page.h"


void home_refresh_navi_cont(bool state)
{
    UI_LAYOUT_BIND_VALID("home", navi_cont, "navigation.container")

    if (state)
        lv_obj_remove_flag(navi_cont, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(navi_cont, LV_OBJ_FLAG_HIDDEN);
}

void home_refresh_nav_road(char *value)
{
    UI_LAYOUT_BIND_VALID("home", road_label, "navigation.road")

    lv_label_set_text(road_label, value);

    return;
}

void home_refresh_nav_image(const char *value)
{
    UI_LAYOUT_BIND_VALID("home", navi_image, "navigation.image")

    lv_image_set_src(navi_image, value);

    return;
}

bool file_exists(const char *path)
{
    lv_fs_file_t file;
    lv_fs_res_t res = lv_fs_open(&file, path, LV_FS_MODE_RD);
    if (res == LV_FS_RES_OK) {
        lv_fs_close(&file);
        return true;
    }
    return false;
}

void home_refresh_nav_distance(const char *value)
{

    UI_LAYOUT_BIND_VALID("home", distance_label, "navigation.distance")

    lv_label_set_text(distance_label, value);

    return;
}

void home_refresh_navigation(const home_viewmodel_t *vm)
{
    if (!vm)
        return;
    home_refresh_animation_state(!vm->navigation_active);
    home_refresh_navi_cont(vm->navigation_active);
    if (!vm->navigation_active)
        return;
    if (!vm->navigation_valid) {
        home_refresh_nav_distance("");
        home_refresh_nav_image(LVGL_IMAGE_PATH(navi / icon_nav_01.png));
        return;
    }
    char image[256];
    lv_snprintf(image, sizeof(image), LVGL_IMAGE_PATH(navi / icon_nav_ % 02d.png),
                vm->navigation.icon);
    home_refresh_nav_image(file_exists(image) ? image : LVGL_IMAGE_PATH(navi / icon_nav_01.png));
    home_refresh_nav_distance(vm->navigation_distance);
}
