#include "ui_layout_statusbar.h"
/**
 * @file ui_template.c
 * @brief Template UI registration and page lifecycle adapters.
 */

#include "ui_template.h"
#include "hcn_page_surface.h"
#include "ui_layout_home.h"
#include "ui_layout_launcher.h"
#include "ui_layout_module.h"
#include "ui_layout_setting.h"
#include "ui_layout_radio.h"
#include "ui_layout_dvr.h"
#include "ui_layout_music.h"
#include "ui_layout_bt_music.h"
#include "ui_init.h"
#include "displayfocusmanager.h"
#include "frameworks/ui_shared_apps.h"

#include <string.h>

#include "hcn_ui.h"
#include "hcn_lang.h"
#include "custom/custom.h"
#include "logic.h"
#include "vehicle_services.h"
#include "dev_state.h"
#include "animation_ctrl.h"
#include "window_manager.h"
#include "link_logic.h"
#include "ota_logic.h"
#include "dvr_logic.h"

ui_manager_t ui_manager;

static int s_home_layout_active;

static void launcher_selfcheck_finished(bool completed)
{
    ui_layout_statusbar_set_selfcheck(false);
    if (completed) {
        vs_check_self_set(CHECK_SELF_STATE_SUCCESS);
        LV_LOG_USER("Launcher display self-check complete");
    }
}

static void launcher_selfcheck_start(void)
{
    vs_check_self_set(CHECK_SELF_STATE_START);
    ui_layout_statusbar_set_selfcheck(true);
    LV_LOG_USER("Launcher display self-check start");
    ui_layout_launcher_start_selfcheck(launcher_selfcheck_finished);
}

int hcn_ui_template_home_layout_active(void)
{
    return s_home_layout_active;
}

static void template_home_create(lv_obj_t **screen)
{
    const char *layout_page = "launcher";
    lv_obj_t *layout_screen;

    if (strcmp(layout_page, "home") == 0) {
        hcn_layout_home_benchmark(&ui_manager);
    }
    layout_screen = ui_layout_page_module_open(layout_page);
    if (layout_screen != NULL) {
        s_home_layout_active = strcmp(layout_page, "home") == 0;
        *screen = layout_screen;
        return;
    }

    LV_LOG_ERROR("%s layout unavailable", layout_page);
    *screen = hcn_page_surface_create_root();
}

static void template_home_enter(void)
{
    if (s_home_layout_active) {
        global_refresh_home();
    }
}

static void template_home_leave(void)
{
    if (s_home_layout_active) {
        home_refresh_animation_state(false);
    }
}

static void template_settings_create(lv_obj_t **screen)
{
    *screen = ui_layout_page_module_open("setting");
    if (*screen == NULL) {
        LV_LOG_ERROR("setting layout unavailable");
    }
}

static void template_phone_create(lv_obj_t **screen)
{
    phone_page_create(&ui_manager);
    *screen = phone_page_get(&ui_manager)->obj;
}

static void template_ota_create(lv_obj_t **screen)
{
    ota_page_create(&ui_manager);
    *screen = ota_page_get(&ui_manager)->obj;
}

static void template_radio_create(lv_obj_t **screen)
{
    *screen = ui_layout_page_module_open("radio");
    if (*screen == NULL) {
        LV_LOG_ERROR("radio layout unavailable");
    }
}

static void template_bt_music_create(lv_obj_t **screen)
{
    *screen = ui_layout_page_module_open("bt_music");
}

static void template_music_create(lv_obj_t **screen)
{
    *screen = ui_layout_page_module_open("music");
}

static void template_dvr_create(lv_obj_t **screen)
{
    *screen = ui_layout_page_module_open("dvr");
    if (*screen == NULL)
        LV_LOG_ERROR("dvr layout unavailable");
}

static void template_settings_destroy(void)
{
    if (ui_layout_setting_module.close != NULL) {
        ui_layout_setting_module.close();
    }
}

static void template_phone_destroy(void)
{
    on_phone_destory();
    memset(phone_page_get(&ui_manager), 0, sizeof(phone_page_t));
}

static void template_ota_destroy(void)
{
    on_ota_page_destory();
    memset(ota_page_get(&ui_manager), 0, sizeof(ota_page_t));
}

static void template_radio_destroy(void)
{
    ui_layout_radio_stop();
}

static void template_dvr_destroy(void)
{
    ui_layout_dvr_stop();
}

int hcn_ui_template_init(void)
{
    const app_desc_t home_desc = {
        .app_id = APP_HOME,
        .priority = APP_PRIORITY_SYSTEM,
        .name = "TemplateHome",
        .statusbar_policy = APP_STATUSBAR_SHOW,
        .init_cb = template_home_create,
        .destroy_cb = NULL,
        .screen_policy = APP_SCREEN_PERSISTENT,
        .on_enter = template_home_enter,
        .on_leave = template_home_leave,
    };
    const app_desc_t settings_desc = {
        .app_id = APP_SETTINGS,
        .priority = APP_PRIORITY_LOW,
        .name = "TemplateSettings",
        .init_cb = template_settings_create,
        .destroy_cb = template_settings_destroy,
        .screen_policy = APP_SCREEN_TRANSIENT,
    };
    const app_desc_t phone_desc = {
        .app_id = APP_PHONE,
        .priority = APP_PRIORITY_LOW,
        .name = "TemplatePhone",
        .init_cb = template_phone_create,
        .destroy_cb = template_phone_destroy,
        .screen_policy = APP_SCREEN_TRANSIENT,
    };
    const app_desc_t ota_desc = {
        .app_id = APP_OTA,
        .priority = APP_PRIORITY_LOW,
        .name = "TemplateOTA",
        .init_cb = template_ota_create,
        .destroy_cb = template_ota_destroy,
        .screen_policy = APP_SCREEN_TRANSIENT,
    };
    const app_desc_t radio_desc = {
        .app_id = APP_RADIO,
        .priority = APP_PRIORITY_LOW,
        .name = "TemplateRadio",
        .statusbar_policy = APP_STATUSBAR_SHOW,
        .init_cb = template_radio_create,
        .destroy_cb = template_radio_destroy,
        .screen_policy = APP_SCREEN_TRANSIENT,
    };
    const app_desc_t dvr_desc = {
        .app_id = APP_DVR,
        .priority = APP_PRIORITY_LOW,
        .name = "TemplateDVR",
        .statusbar_policy = APP_STATUSBAR_SHOW,
        .init_cb = template_dvr_create,
        .destroy_cb = template_dvr_destroy,
        .screen_policy = APP_SCREEN_TRANSIENT,
    };

#ifdef HCN_APP_HAVE_MUSIC
    const app_desc_t music_desc = {
        .app_id = APP_MUSIC,
        .priority = APP_PRIORITY_LOW,
        .name = "TemplateMusic",
        .statusbar_policy = APP_STATUSBAR_SHOW,
        .init_cb = template_music_create,
        .destroy_cb = ui_layout_music_stop,
        .screen_policy = APP_SCREEN_TRANSIENT,
    };
    if (displayfocusmanager_register_app(&music_desc) != APP_OK)
        return -1;
#endif
#ifdef HCN_APP_HAVE_BT
    const app_desc_t bt_music_desc = {
        .app_id = APP_BT_MUSIC,
        .priority = APP_PRIORITY_LOW,
        .name = "TemplateBluetoothMusic",
        .statusbar_policy = APP_STATUSBAR_SHOW,
        .init_cb = template_bt_music_create,
        .destroy_cb = ui_layout_bt_music_stop,
        .screen_policy = APP_SCREEN_TRANSIENT,
    };
    if (displayfocusmanager_register_app(&bt_music_desc) != APP_OK)
        return -1;
#endif
    hcn_font_list_init();
    hcn_set_language((lang_type_t)vs_language_get());
    ui_manager_init(&ui_manager, false);
    if (ui_layout_page_modules_init() != 0) {
        return -1;
    }

    if (displayfocusmanager_register_app(&home_desc) != APP_OK ||
        displayfocusmanager_register_app(&settings_desc) != APP_OK ||
        displayfocusmanager_register_app(&phone_desc) != APP_OK ||
        displayfocusmanager_register_app(&ota_desc) != APP_OK ||
        displayfocusmanager_register_app(&radio_desc) != APP_OK ||
        displayfocusmanager_register_app(&dvr_desc) != APP_OK ||
        hcn_ui_shared_apps_register() != APP_OK) {
        return -1;
    }

    if (displayfocusmanager_open_app(APP_HOME) != APP_OK) {
        return -1;
    }

    if (ui_layout_statusbar_init(NULL) != 0)
        return -1;

    custom_init();
    if (!s_home_layout_active) {
        launcher_selfcheck_start();
    }
    return 0;
}

void hcn_ui_template_deinit(void)
{
    ui_layout_statusbar_deinit();
    ui_layout_page_modules_deinit();
    memset(&ui_manager, 0, sizeof(ui_manager));
}
