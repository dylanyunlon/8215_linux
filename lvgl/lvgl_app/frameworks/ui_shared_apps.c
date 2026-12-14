/**
 * @file ui_shared_apps.c
 * @brief Registration and lifecycle for apps shared by both UI variants.
 */

#include "ui_shared_apps.h"
#include "displayfocusmanager.h"
#include "ui_variant.h"
#include "ui_layout_page.h"
#include <string.h>

#ifdef HCN_APP_HAVE_BT
#include <bluetooth/vs_bt.h>
#include "mvvm/viewmodel/call_viewmodel.h"
#include "port/bt_focus_adapter.h"
#include "screens/ui_Bluetooth.h"
#endif

#ifdef LVGL_BUILD_CARPLAY
#include <projection/vs_projection.h>
#include "carplayapp_ui.h"
#include "carplaysetting_ui.h"
#endif

#ifdef HCN_APP_HAVE_BT

static ui_layout_page_t s_call_popup;
static bool s_shared_initialized;

static void shared_call_action(void *user, const char *page, const char *action,
                               lv_event_code_t event, lv_obj_t *widget)
{
    (void)user;
    (void)page;
    (void)widget;
    if (event != LV_EVENT_CLICKED)
        return;
    if (strcmp(action, "accept") == 0)
        (void)call_viewmodel_accept();
    else if (strcmp(action, "hangup") == 0)
        (void)call_viewmodel_hangup();
}

static void shared_call_text(const char *bind, const char *text)
{
    lv_obj_t *label = ui_layout_page_bind_widget("call_popup", bind);
    if (label != NULL && strcmp(lv_label_get_text(label), text) != 0)
        lv_label_set_text(label, text);
}

/** VM 通知及首帧渲染都在 UI 线程执行，不定时读取 VS。 */
static int shared_call_render(void)
{
    const call_viewmodel_t *state = call_viewmodel_get();
    if (hcn_ui_active_variant() != HCN_UI_VARIANT_TEMPLATE || !state->active) {
        if (s_call_popup.root != NULL)
            ui_layout_page_close(&s_call_popup);
        return APP_OK;
    }
    if (s_call_popup.root == NULL &&
        ui_layout_page_create_in(&s_call_popup, "call_popup", lv_layer_top()) == NULL)
        return APP_ERR_INIT;
    lv_obj_move_foreground(s_call_popup.root);
    shared_call_text("call.title", state->incoming ? "蓝牙来电" : "通话中");
    shared_call_text("call.number", state->number);
    shared_call_text("call.name", state->contact);
    lv_obj_t *accept = ui_layout_page_bind_widget("call_popup", "call.accept");
    if (accept != NULL)
        lv_obj_set_hidden(accept, !state->incoming);
    return APP_OK;
}

static void shared_call_refresh(void *context)
{
    (void)context;
    (void)shared_call_render();
}

/** VS 在消费线程派发；这里只处理页面导航和失效刷新，不执行 SDK 操作。 */
static int s_bt_subscription;
static void shared_bt_changed(unsigned events, void *user_data)
{
    (void)user_data;
    if (events & VS_BT_EVENT_OPEN_REQUEST)
        displayfocusmanager_open_app(APP_BLUETOOTH);
    if (events & VS_BT_EVENT_HOME_REQUEST)
        displayfocusmanager_go_home();
    if (events & VS_BT_EVENT_STATE) {
        bt_focus_adapter_sync();
        ui_Bluetooth_refresh();
    }
}

static void shared_bt_on_enter(void)
{
    vs_bt_start(NULL);
}
#endif

int hcn_ui_shared_apps_register(void)
{
    int ret = APP_OK;

#ifdef HCN_APP_HAVE_BT
    const app_desc_t bluetooth_desc = {
        .app_id = APP_BLUETOOTH,
        .priority = APP_PRIORITY_LOW,
        .name = "Bluetooth",
        .init_cb = ui_Bluetooth_screen_init,
        .destroy_cb = ui_Bluetooth_screen_destroy,
        .screen_policy = APP_SCREEN_PERSISTENT,
        .on_enter = shared_bt_on_enter,
    };
    ret = displayfocusmanager_register_app(&bluetooth_desc);
    if (ret != APP_OK) {
        return ret;
    }
#endif

#ifdef LVGL_BUILD_CARPLAY
    const app_desc_t carplay_desc = {
        .app_id = APP_CARPLAY,
        .priority = APP_PRIORITY_LOW,
        .name = "CarPlayApp",
        .init_cb = ui_CarPlayApp_screen_init,
        .destroy_cb = ui_CarPlayApp_screen_destroy,
        .screen_policy = APP_SCREEN_PERSISTENT,
    };
    ret = displayfocusmanager_register_app(&carplay_desc);
    if (ret != APP_OK) {
        return ret;
    }

    const app_desc_t carplay_settings_desc = {
        .app_id = APP_CARPLAY_SETTINGS,
        .priority = APP_PRIORITY_LOW,
        .name = "CarPlaySetting",
        .init_cb = ui_CarPlaySetting_screen_init,
        .destroy_cb = ui_CarPlaySetting_screen_destroy,
        .screen_policy = APP_SCREEN_PERSISTENT,
    };
    ret = displayfocusmanager_register_app(&carplay_settings_desc);
    if (ret != APP_OK) {
        return ret;
    }
#endif

    return ret;
}

int hcn_ui_shared_apps_init(void)
{
#ifdef HCN_APP_HAVE_BT
    if (s_shared_initialized)
        return APP_OK;
    s_bt_subscription = vs_bt_subscribe(shared_bt_changed, NULL);
    if (s_bt_subscription < 0) {
        s_bt_subscription = 0;
        return APP_ERR_INIT;
    }
    if (bt_focus_adapter_init() != 0) {
        vs_bt_unsubscribe(s_bt_subscription);
        s_bt_subscription = 0;
        return APP_ERR_INIT;
    }
    if (ui_layout_page_action_register("call_popup", "accept", shared_call_action, NULL) != 0 ||
        ui_layout_page_action_register("call_popup", "hangup", shared_call_action, NULL) != 0 ||
        call_viewmodel_open(shared_call_refresh, NULL) != 0) {
        ui_layout_page_action_unregister("call_popup", "accept");
        ui_layout_page_action_unregister("call_popup", "hangup");
        bt_focus_adapter_deinit();
        vs_bt_unsubscribe(s_bt_subscription);
        s_bt_subscription = 0;
        return APP_ERR_INIT;
    }
    s_shared_initialized = true;
    if (shared_call_render() != APP_OK) {
        hcn_ui_shared_apps_deinit();
        return APP_ERR_INIT;
    }
#endif
    return APP_OK;
}

void hcn_ui_shared_apps_open_bluetooth(void)
{
#ifdef HCN_APP_HAVE_BT
    vs_bt_start(NULL);
    displayfocusmanager_open_app(APP_BLUETOOTH);
#endif
}

void hcn_ui_shared_apps_open_carplay(void)
{
#ifdef LVGL_BUILD_CARPLAY
    vs_carplay_snapshot_t state;
    if (vs_carplay_get_snapshot(&state) == 0 && state.connected && state.display_allowed) {
        if (displayfocusmanager_open_app(APP_CARPLAY) == APP_OK)
            vs_carplay_request_ui();
    } else {
        displayfocusmanager_open_app(APP_CARPLAY_SETTINGS);
    }
#endif
}

void hcn_ui_shared_apps_deinit(void)
{
#ifdef HCN_APP_HAVE_BT
    if (!s_shared_initialized)
        return;
    s_shared_initialized = false;
    call_viewmodel_close();
    ui_layout_page_close(&s_call_popup);
    ui_layout_page_action_unregister("call_popup", "accept");
    ui_layout_page_action_unregister("call_popup", "hangup");
    bt_focus_adapter_deinit();
    vs_bt_unsubscribe(s_bt_subscription);
    s_bt_subscription = 0;
#endif
}
