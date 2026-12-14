#include "ui_layout_setting.h"
#include "ui_layout_setting_subpages.h"
#include "ui_layout_page.h"
#include "hcn_theme.h"
#include "hcn_lang.h"
#include "mvvm/viewmodel/settings_viewmodel.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define SETTING_LAYOUT_PAGE "setting"

typedef struct {
    const char *key;
    const char *action;
} setting_panel_t;

typedef enum {
    SETTING_PENDING,
    SETTING_SUBPAGE,
    SETTING_THEME,
    SETTING_LANGUAGE,
    SETTING_VOLUME,
    SETTING_BRIGHTNESS_PREVIEW
} setting_operation_t;

typedef struct {
    const char *panel;
    const char *action;
    setting_operation_t operation;
    int value;
    const char *bind;
} setting_control_t;

static const setting_panel_t s_panels[] = {
    {"tpms", "select_tpms"},         {"energy", "select_energy"},
    {"language", "select_language"}, {"audio", "select_audio"},
    {"display", "select_display"},   {"device", "select_device"},
    {"time", "select_time"},         {"sensitivity", "select_sensitivity"},
    {"nfc", "select_nfc"},           {"helmet", "select_helmet"},
    {"radar", "select_radar"},       {"password", "select_password"}};

static const setting_control_t s_controls[] = {
    {"energy", "energy_last", SETTING_PENDING},
    {"energy", "energy_5", SETTING_PENDING},
    {"energy", "energy_20", SETTING_PENDING},
    {"language", "language_zh", SETTING_LANGUAGE, 0},
    {"language", "language_en", SETTING_LANGUAGE, 1},
    {"audio", "volume_navigation", SETTING_VOLUME, VS_AUDIO_VOLUME_NAVIGATION},
    {"audio", "volume_call", SETTING_VOLUME, VS_AUDIO_VOLUME_CALL},
    {"audio", "volume_media", SETTING_VOLUME, VS_AUDIO_VOLUME_MEDIA},
    {"audio", "commit_navigation", SETTING_VOLUME, VS_AUDIO_VOLUME_NAVIGATION},
    {"audio", "commit_call", SETTING_VOLUME, VS_AUDIO_VOLUME_CALL},
    {"audio", "commit_media", SETTING_VOLUME, VS_AUDIO_VOLUME_MEDIA},
    {"audio", "output_helmet", SETTING_PENDING},
    {"audio", "output_speaker", SETTING_PENDING},
    {"display", "theme_day", SETTING_THEME, HCN_THEME_MODE_DAY},
    {"display", "theme_night", SETTING_THEME, HCN_THEME_MODE_NIGHT},
    {"display", "theme_auto", SETTING_THEME, HCN_THEME_MODE_AUTO},
    {"display", "brightness_preview", SETTING_BRIGHTNESS_PREVIEW, 0, "setting.brightness.value"},
    {"display", "brightness_commit", SETTING_PENDING},
    {"display", "auto_brightness", SETTING_PENDING},
    {"time", "hour_12", SETTING_PENDING},
    {"time", "hour_24", SETTING_PENDING},
    {"time", "date_ymd", SETTING_PENDING},
    {"time", "date_dmy", SETTING_PENDING},
    {"sensitivity", "sensitivity_0", SETTING_PENDING},
    {"sensitivity", "sensitivity_1", SETTING_PENDING},
    {"sensitivity", "sensitivity_2", SETTING_PENDING},
    {"nfc", "nfc_learn", SETTING_SUBPAGE},
    {"nfc", "nfc_delete", SETTING_SUBPAGE},
    {"nfc", "nfc_cards", SETTING_SUBPAGE},
    {"helmet", "helmet_power", SETTING_PENDING},
    {"helmet", "helmet_search", SETTING_PENDING},
    {"helmet", "helmet_connect_1", SETTING_PENDING},
    {"helmet", "helmet_disconnect_1", SETTING_PENDING},
    {"helmet", "helmet_connect_2", SETTING_PENDING},
    {"helmet", "helmet_disconnect_2", SETTING_PENDING},
    {"radar", "radar_0", SETTING_PENDING},
    {"radar", "radar_1", SETTING_PENDING},
    {"password", "password_0", SETTING_PENDING},
    {"password", "password_1", SETTING_PENDING},
    {"password", "password_set", SETTING_SUBPAGE}};

static ui_layout_page_t s_setting_page;
static ui_layout_page_t s_content_page;
static size_t s_selected_panel;
static bool s_content_open;
static bool s_actions_registered;
static settings_viewmodel_t s_viewmodel;
static int s_theme_subscription;

static void setting_selection(const char *key, bool selected);

static int s_local_selection[12];

static const char *setting_choice_group(const char *action)
{
    if (strncmp(action, "hour_", 5) == 0)
        return "hour_";
    if (strncmp(action, "date_", 5) == 0)
        return "date_";
    if (strncmp(action, "output_", 7) == 0)
        return "output_";
    return NULL;
}

static void setting_select_control(const setting_control_t *selected)
{
    const char *group = setting_choice_group(selected->action);
    char bind[96];
    for (size_t index = 0; index < sizeof(s_controls) / sizeof(s_controls[0]); index++) {
        const setting_control_t *control = &s_controls[index];
        if (strcmp(control->panel, selected->panel) != 0)
            continue;
        if (group != NULL && strncmp(control->action, group, strlen(group)) != 0)
            continue;
        (void)snprintf(bind, sizeof(bind), "setting.selection.%s", control->action);
        setting_selection(bind, control == selected);
    }
}

static void setting_panel_style(void)
{
    lv_obj_t *scroll = ui_layout_page_bind_widget(s_content_page.name, "setting.audio.scroll");
    if (scroll != NULL) {
        for (uint32_t index = 0; index < lv_obj_get_child_count(scroll); index++) {
            lv_obj_t *row = lv_obj_get_child(scroll, index);
            lv_obj_set_clickable(row, false);
            lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
            lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLL_ELASTIC);
            lv_obj_set_scroll_dir(row, LV_DIR_VER);
            lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_OFF);
        }
    }
    for (size_t index = 0; index < sizeof(s_controls) / sizeof(s_controls[0]); index++) {
        const setting_control_t *control = &s_controls[index];
        char bind[96];
        lv_obj_t *widget;
        if (strcmp(control->panel, s_panels[s_selected_panel].key) != 0)
            continue;
        (void)snprintf(bind, sizeof(bind), "setting.selection.%s", control->action);
        widget = ui_layout_page_bind_widget(s_content_page.name, bind);
        if (widget != NULL) {
            if (lv_obj_check_type(widget, &lv_image_class))
                lv_image_set_inner_align(widget, LV_IMAGE_ALIGN_STRETCH);
            lv_obj_remove_flag(widget, LV_OBJ_FLAG_CLICKABLE);
        }
        if (control->operation != SETTING_VOLUME &&
            control->operation != SETTING_BRIGHTNESS_PREVIEW)
            continue;
        (void)snprintf(bind, sizeof(bind), "setting.%s",
                       control->operation == SETTING_BRIGHTNESS_PREVIEW ? "brightness"
                                                                        : "audio.navigation");
        if (control->operation == SETTING_VOLUME) {
            const char *channel = control->action + strlen("volume_");
            (void)snprintf(bind, sizeof(bind), "setting.audio.%s", channel);
        }
        widget = ui_layout_page_bind_widget(s_content_page.name, bind);
        if (widget == NULL)
            continue;
        lv_obj_set_style_bg_opa(widget, LV_OPA_TRANSP, LV_PART_KNOB);
        lv_obj_set_style_pad_all(widget, 0, LV_PART_KNOB);
        lv_obj_set_style_radius(widget, 7, LV_PART_MAIN);
        lv_obj_set_style_radius(widget, 7, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(widget, lv_color_hex(0x075c58), LV_PART_MAIN);
        lv_obj_set_style_bg_color(widget, lv_color_hex(0x00c4b4), LV_PART_INDICATOR);
    }
    if (s_local_selection[s_selected_panel] >= 0)
        setting_select_control(&s_controls[s_local_selection[s_selected_panel]]);
}

static void setting_selection(const char *key, bool selected)
{
    lv_obj_t *marker = ui_layout_page_bind_widget(s_content_page.name, key);
    if (marker != NULL && lv_obj_is_valid(marker)) {
        lv_obj_set_hidden(marker, !selected);
        lv_obj_t *button = lv_obj_get_parent(marker);
        if (lv_obj_check_type(marker, &lv_button_class)) {
            lv_obj_set_style_border_width(button, selected ? 0 : 1, LV_PART_MAIN);
            lv_obj_set_style_bg_opa(button, selected ? LV_OPA_TRANSP : 100, LV_PART_MAIN);
        }
        lv_obj_t *label = lv_obj_get_child(button, -1);
        if (label != NULL && lv_obj_check_type(label, &lv_label_class)) {
            uint32_t color =
                selected ? 0x21d4c8 : (lv_obj_get_width(button) < 492 ? 0x107c76 : 0x999999);
            if (strncmp(key, "setting.selection.output_", 25) == 0 && !selected &&
                hcn_theme_current() == UI_LAYOUT_THEME_DAY)
                color = 0xa0ded8;
            lv_obj_set_style_text_color(label, lv_color_hex(color), LV_PART_MAIN);
        }
    }
}

/** 三类滑条读取各自 VM 字段，按压时保留手指位置，事件后同步数字。 */
static void setting_volume_refresh(void)
{
    const char *keys[] = {"media", "navigation", "call"};
    const int volumes[] = {s_viewmodel.snapshot.volume, s_viewmodel.snapshot.navigation_volume,
                           s_viewmodel.snapshot.call_volume};
    const unsigned bits[] = {SETTINGS_MODEL_VOLUME, SETTINGS_MODEL_NAVIGATION_VOLUME,
                             SETTINGS_MODEL_CALL_VOLUME};
    for (size_t index = 0; index < sizeof(keys) / sizeof(keys[0]); ++index) {
        char bind[64];
        (void)snprintf(bind, sizeof(bind), "setting.audio.%s", keys[index]);
        lv_obj_t *slider = ui_layout_page_bind_widget(s_content_page.name, bind);
        (void)snprintf(bind, sizeof(bind), "setting.audio.%s.value", keys[index]);
        lv_obj_t *label = ui_layout_page_bind_widget(s_content_page.name, bind);
        if (slider == NULL || !lv_obj_check_type(slider, &lv_slider_class)) {
            continue;
        }
        if (!(s_viewmodel.snapshot.valid & bits[index])) {
            lv_obj_add_state(slider, LV_STATE_DISABLED);
            if (label != NULL) {
                lv_label_set_text(label, "--");
            }
            continue;
        }
        lv_obj_remove_state(slider, LV_STATE_DISABLED);
        lv_slider_set_range(slider, 0, 100);
        bool pressed = lv_obj_has_state(slider, LV_STATE_PRESSED);
        if (!pressed) {
            lv_slider_set_value(slider, volumes[index], LV_ANIM_OFF);
        }
        if (label != NULL) {
            lv_label_set_text_fmt(label, "%d", pressed ? (int)lv_slider_get_value(slider)
                                                       : volumes[index]);
        }
    }
}

/** 从同一 VM 快照渲染百分比及自动模式，不向服务查询。 */
static void setting_brightness_refresh(void)
{
    int percent = s_viewmodel.snapshot.brightness;
    bool automatic = s_viewmodel.snapshot.automatic;
    lv_obj_t *slider = ui_layout_page_bind_widget(s_content_page.name, "setting.brightness");
    lv_obj_t *label = ui_layout_page_bind_widget(s_content_page.name, "setting.brightness.value");
    if (!slider || !lv_obj_check_type(slider, &lv_slider_class))
        return;
    if (!(s_viewmodel.snapshot.valid & SETTINGS_MODEL_BRIGHTNESS)) {
        lv_obj_add_state(slider, LV_STATE_DISABLED);
        if (label)
            lv_label_set_text(label, "--");
        return;
    }
    lv_obj_remove_state(slider, LV_STATE_DISABLED);
    lv_slider_set_range(slider, 0, 100);
    lv_slider_set_value(slider, percent, LV_ANIM_OFF);
    if (label)
        lv_label_set_text_fmt(label, "%d%%", percent);
    (void)ui_layout_set_image_sources(s_content_page.layout, "setting.brightness.auto",
                                      automatic ? "@img/default/setting/icon_switch_on.png"
                                                : "@img/default/setting/icon_switch_off.png",
                                      automatic ? "@img/day/setting/icon_switch_on.png"
                                                : "@img/day/setting/icon_switch_off.png");
}

/** 只渲染 VM 快照；首次打开、来源事件或引擎换肤后在 UI 线程调用。 */
static void setting_refresh(void)
{
    lv_obj_t *widget;
    if (!s_content_open)
        return;
    if (strcmp(s_panels[s_selected_panel].key, "audio") == 0)
        setting_volume_refresh();
    for (size_t index = 0; index < sizeof(s_controls) / sizeof(s_controls[0]); index++) {
        char bind[96];
        if (strcmp(s_controls[index].panel, s_panels[s_selected_panel].key) != 0)
            continue;
        (void)snprintf(bind, sizeof(bind), "setting.selection.%s", s_controls[index].action);
        lv_obj_t *marker = ui_layout_page_bind_widget(s_content_page.name, bind);
        if (marker != NULL)
            setting_selection(bind, !lv_obj_has_flag(marker, LV_OBJ_FLAG_HIDDEN));
    }
    if (strcmp(s_panels[s_selected_panel].key, "display") == 0) {
        setting_brightness_refresh();
        int mode = s_viewmodel.snapshot.theme;
        bool valid = (s_viewmodel.snapshot.valid & SETTINGS_MODEL_THEME) != 0;
        setting_selection("setting.selection.theme_day", valid && mode == HCN_THEME_MODE_DAY);
        setting_selection("setting.selection.theme_night", valid && mode == HCN_THEME_MODE_NIGHT);
        setting_selection("setting.selection.theme_auto", valid && mode == HCN_THEME_MODE_AUTO);
    } else if (strcmp(s_panels[s_selected_panel].key, "language") == 0) {
        int language = s_viewmodel.snapshot.language;
        bool valid = (s_viewmodel.snapshot.valid & SETTINGS_MODEL_LANGUAGE) != 0;
        setting_selection("setting.selection.language_zh", valid && language == 0);
        setting_selection("setting.selection.language_en", valid && language == 1);
    } else if (strcmp(s_panels[s_selected_panel].key, "device") == 0) {
        const char *version = s_viewmodel.snapshot.valid & SETTINGS_MODEL_VERSION
                                  ? s_viewmodel.snapshot.version : "--";
        widget = ui_layout_page_bind_widget(s_content_page.name, "setting.device.version");
        if (widget != NULL && lv_obj_is_valid(widget)) {
            lv_label_set_text(widget, version != NULL && version[0] != '\0' ? version : "--");
        }
    }
}

/** 消费线程收到 VM 事件后应用语言显示适配，随后从快照渲染。 */
static void setting_model_changed(unsigned changes, void *context)
{
    (void)context;
    if ((changes & SETTINGS_MODEL_LANGUAGE) &&
        (s_viewmodel.snapshot.valid & SETTINGS_MODEL_LANGUAGE)) {
        hcn_set_language((lang_type_t)s_viewmodel.snapshot.language);
        ui_layout_page_refresh_text_all();
    }
    setting_refresh();
}

/** 引擎换肤后重绘选中态，不读取 VS 或写回设置。 */
static void setting_theme_changed(ui_layout_theme_t theme, void *context)
{
    (void)theme;
    (void)context;
    setting_refresh();
}

/** View 提取交互参数并交给 VM；尚无服务的入口只保留页面内占位响应。 */
static void setting_control_action(void *user, const char *page, const char *action,
                                   lv_event_code_t event, lv_obj_t *widget)
{
    const setting_control_t *control = user;
    lv_obj_t *label;
    (void)event;
    if (control == NULL || !s_content_open || strcmp(page, s_content_page.name) != 0)
        return;
    if (control->operation == SETTING_VOLUME) {
        if (!lv_obj_check_type(widget, &lv_slider_class)) {
            return;
        }
        int result = settings_viewmodel_set_category_volume(
            &s_viewmodel, (vs_audio_volume_type_t)control->value, (int)lv_slider_get_value(widget));
        if (result != 0) {
            LV_LOG_WARN("category volume update failed: %d", result);
            setting_volume_refresh();
        }
        return;
    }
    if (strcmp(action, "brightness_preview") == 0 || strcmp(action, "brightness_commit") == 0) {
        if (!lv_obj_check_type(widget, &lv_slider_class)) {
            return;
        }
        int result = settings_viewmodel_set_brightness(&s_viewmodel,
                                                       (int)lv_slider_get_value(widget));
        if (result != 0) {
            LV_LOG_WARN("brightness update failed: %d", result);
            setting_brightness_refresh();
        }
        return;
    }
    if (strcmp(action, "auto_brightness") == 0) {
        int result = settings_viewmodel_toggle_automatic(&s_viewmodel);
        if (result != 0) {
            LV_LOG_WARN("automatic brightness update failed: %d", result);
        }
        return;
    }
    switch (control->operation) {
    case SETTING_SUBPAGE:
        if (!ui_layout_setting_subpage_open(&s_content_page, action)) {
            LV_LOG_ERROR("setting subpage open failed: %s", action);
        }
        break;
    case SETTING_LANGUAGE:
        if (settings_viewmodel_set_language(&s_viewmodel, control->value) != 0) {
            LV_LOG_WARN("language update failed: %d", control->value);
        }
        break;
    case SETTING_THEME:
        if (settings_viewmodel_set_theme(&s_viewmodel, control->value) != 0) {
            LV_LOG_WARN("theme update failed: %d", control->value);
        } else {
            /* 设置页直接应用；光感来源变化仍使用全局溶解入口。 */
            (void)hcn_theme_set_mode((uint8_t)control->value);
        }
        break;
    case SETTING_VOLUME:
        break;
    case SETTING_BRIGHTNESS_PREVIEW:
        label = ui_layout_page_bind_widget(page, control->bind);
        if (label != NULL && lv_obj_is_valid(label)) {
            lv_label_set_text_fmt(label,
                                  "%d%%",
                                  (int)lv_slider_get_value(widget));
        }
        break;
    case SETTING_PENDING:
        if (!lv_obj_check_type(widget, &lv_slider_class)) {
            s_local_selection[s_selected_panel] = (int)(control - s_controls);
            setting_select_control(control);
        }
        if (lv_obj_check_type(widget, &lv_slider_class)) {
            LV_LOG_USER("setting action=%s value=%d pending service", action,
                        (int)lv_slider_get_value(widget));
        } else {
            LV_LOG_USER("setting action=%s pending service", action);
        }
        break;
    }
}

static int setting_control_actions(const char *key, const char *page, bool enable)
{
    for (size_t index = 0; index < sizeof(s_controls) / sizeof(s_controls[0]); index++) {
        const setting_control_t *control = &s_controls[index];
        if (strcmp(control->panel, key) != 0)
            continue;
        if (enable) {
            if (ui_layout_page_action_register(page, control->action, setting_control_action,
                                               (void *)control) != 0) {
                setting_control_actions(key, page, false);
                return -1;
            }
        } else {
            (void)ui_layout_page_action_unregister(page, control->action);
        }
    }
    return 0;
}

/*
 * 先关闭嵌套子页并注销内容 action，再删除内容布局，避免残留回调访问失效控件。
 */
static void setting_content_close(void)
{
    if (!s_content_open)
        return;
    ui_layout_setting_subpages_close();
    setting_control_actions(s_panels[s_selected_panel].key, s_content_page.name, false);
    ui_layout_page_close(&s_content_page);
    s_content_open = false;
}

static bool setting_select_panel(size_t selected)
{
    char page[32];
    char bind[64];
    lv_obj_t *parent;
    if (selected >= sizeof(s_panels) / sizeof(s_panels[0]))
        return false;
    if (s_content_open && selected == s_selected_panel)
        return true;
    parent = ui_layout_page_bind_widget(SETTING_LAYOUT_PAGE, "setting.content");
    if (parent == NULL)
        return false;
    setting_content_close();
    (void)snprintf(page, sizeof(page), "setting_%s", s_panels[selected].key);
    if (setting_control_actions(s_panels[selected].key, page, true) != 0)
        return false;
    bool grouped = strcmp(page, "setting_nfc") == 0 || strcmp(page, "setting_password") == 0;
    lv_obj_t *content = grouped ? ui_layout_page_create_fragment_in(
                                      &s_content_page, page, "setting.fragment.panel", page, parent)
                                : ui_layout_page_create_in(&s_content_page, page, parent);
    if (content == NULL) {
        setting_control_actions(s_panels[selected].key, page, false);
        return false;
    }
    s_selected_panel = selected;
    s_content_open = true;
    setting_panel_style();
    for (size_t index = 0; index < sizeof(s_panels) / sizeof(s_panels[0]); index++) {
        (void)snprintf(bind, sizeof(bind), "setting.menu.%s", s_panels[index].key);
        (void)ui_layout_page_list_item_set_selected(SETTING_LAYOUT_PAGE, bind, index == selected);
        if (index == selected) {
            lv_obj_t *item = ui_layout_page_bind_widget(SETTING_LAYOUT_PAGE, bind);
            if (item != NULL)
                lv_obj_scroll_to_view(item, LV_ANIM_ON);
        }
    }
    setting_refresh();
    return true;
}

static void setting_menu_action(void *user, const char *page, const char *action,
                                lv_event_code_t event, lv_obj_t *widget)
{
    const setting_panel_t *panel = user;
    size_t count = sizeof(s_panels) / sizeof(s_panels[0]);
    (void)event;
    (void)widget;
    if (strcmp(page, SETTING_LAYOUT_PAGE) != 0)
        return;
    if (panel != NULL) {
        (void)setting_select_panel((size_t)(panel - s_panels));
    } else if (strcmp(action, "menu_prev") == 0) {
        (void)setting_select_panel((s_selected_panel + count - 1) % count);
    } else {
        (void)setting_select_panel((s_selected_panel + 1) % count);
    }
}

static void setting_actions_unregister(void)
{
    for (size_t index = 0; index < sizeof(s_panels) / sizeof(s_panels[0]); index++) {
        (void)ui_layout_page_action_unregister(SETTING_LAYOUT_PAGE, s_panels[index].action);
    }
    (void)ui_layout_page_action_unregister(SETTING_LAYOUT_PAGE, "menu_prev");
    (void)ui_layout_page_action_unregister(SETTING_LAYOUT_PAGE, "menu_next");
    s_actions_registered = false;
}

/** 先订阅并读取 VM，再创建页面；任何创建失败均回滚订阅与动作注册。 */
static lv_obj_t *setting_module_open(void)
{
    lv_obj_t *root;
    if (s_actions_registered)
        return s_setting_page.root;
    for (size_t index = 0; index < sizeof(s_panels) / sizeof(s_panels[0]); index++) {
        if (ui_layout_page_action_register(SETTING_LAYOUT_PAGE, s_panels[index].action,
                                           setting_menu_action, (void *)&s_panels[index]) != 0) {
            setting_actions_unregister();
            return NULL;
        }
    }
    if (ui_layout_page_action_register(SETTING_LAYOUT_PAGE, "menu_prev", setting_menu_action,
                                       NULL) != 0 ||
        ui_layout_page_action_register(SETTING_LAYOUT_PAGE, "menu_next", setting_menu_action,
                                       NULL) != 0) {
        setting_actions_unregister();
        return NULL;
    }
    s_actions_registered = true;
    for (size_t index = 0; index < sizeof(s_local_selection) / sizeof(s_local_selection[0]);
         index++)
        s_local_selection[index] = -1;
    if (settings_viewmodel_start(&s_viewmodel, setting_model_changed, NULL) != 0) {
        setting_actions_unregister();
        return NULL;
    }
    s_theme_subscription = hcn_theme_subscribe(setting_theme_changed, NULL);
    if (s_theme_subscription < 0) {
        settings_viewmodel_stop(&s_viewmodel);
        setting_actions_unregister();
        return NULL;
    }
    root = ui_layout_page_create(&s_setting_page, SETTING_LAYOUT_PAGE);
    if (root == NULL || !setting_select_panel(0)) {
        hcn_theme_unsubscribe(s_theme_subscription);
        s_theme_subscription = 0;
        settings_viewmodel_stop(&s_viewmodel);
        setting_content_close();
        ui_layout_page_close(&s_setting_page);
        setting_actions_unregister();
        return NULL;
    }
    setting_model_changed(SETTINGS_MODEL_LANGUAGE, NULL);
    return root;
}

/** 先切断来源回调再销毁控件，避免回调访问已释放的页面。 */
static void setting_module_close(void)
{
    settings_viewmodel_stop(&s_viewmodel);
    if (s_theme_subscription > 0) {
        hcn_theme_unsubscribe(s_theme_subscription);
        s_theme_subscription = 0;
    }
    setting_content_close();
    ui_layout_setting_subpages_reset();
    ui_layout_page_close(&s_setting_page);
    setting_actions_unregister();
}

const ui_layout_page_module_t ui_layout_setting_module = {SETTING_LAYOUT_PAGE, setting_module_open,
                                                          setting_module_close};
