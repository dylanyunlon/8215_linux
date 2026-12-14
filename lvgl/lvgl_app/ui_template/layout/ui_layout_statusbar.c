#include "ui_layout_statusbar.h"
#include "ui_layout_page.h"
#include "displayfocusmanager.h"
#include "mvvm/viewmodel/statusbar_viewmodel.h"
#include "hcn_theme.h"
#include "hcn_ui.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/** View 仅将展示语义映射到 JSON bind，不读取服务或转换业务数据。 */
static const char *s_signal_binds[STATUSBAR_INDICATOR_COUNT] = {
    "statusbar.gps",  "statusbar.bt",    "statusbar.high_beam", "statusbar.low_beam",
    "statusbar.left", "statusbar.right", "statusbar.auto_beam", "statusbar.brake",
    "statusbar.position", "statusbar.parking",
};

/** 图标资源的表现配置；日夜目录和文件名由 View 按展示等级选择。 */
typedef struct {
    const char *bind;
    const char *prefix;
    const char *suffix;
} statusbar_level_icon_t;

static const statusbar_level_icon_t s_level_icons[] = {
    {"statusbar.gms", "top_signal", "_4g_s.png"},
    {"statusbar.wifi", "top_wifi", "_n.png"},
};

static ui_layout_page_t s_page;
static int s_theme_subscription;
static bool s_external_visible = true;
static bool s_page_visible = true;
static statusbar_viewmodel_t s_viewmodel;
static bool s_selfcheck_active;
static const char *const s_selfcheck_extra_binds[] = {
    "statusbar.gms", "statusbar.wifi", "statusbar.helmet1", "statusbar.helmet2",
    "statusbar.charging", "statusbar.low_battery", "statusbar.phone_charging", "statusbar.license",
};
static bool s_selfcheck_extra_visible[sizeof(s_selfcheck_extra_binds) /
                                      sizeof(s_selfcheck_extra_binds[0])];
static int32_t s_selfcheck_charging_x;

static void update_visibility(void)
{
    if (s_page.root != NULL)
        lv_obj_set_hidden(s_page.root, !s_external_visible || !s_page_visible);
}

static void page_visibility_changed(bool visible)
{
    s_page_visible = visible;
    update_visibility();
}

static void refresh_signals(uint32_t dirty)
{
    for (size_t i = 0; i < sizeof(s_signal_binds) / sizeof(s_signal_binds[0]); i++) {
        if ((dirty & (1u << i)) == 0) {
            continue;
        }
        int32_t visible = s_viewmodel.indicators[i];
        lv_obj_t *widget;

        widget = ui_layout_page_bind_widget("statusbar", s_signal_binds[i]);
        if (widget == NULL || !lv_obj_is_valid(widget)) {
            continue;
        }

        lv_obj_set_hidden(widget, !(visible || s_selfcheck_active));
    }
}

static void refresh_level_icons(uint32_t dirty)
{
    ui_layout_theme_t theme = hcn_theme_current();
    const char *subdir = theme == UI_LAYOUT_THEME_DAY ? "day" : "default";
    char path[256];

    for (size_t i = 0; i < sizeof(s_level_icons) / sizeof(s_level_icons[0]); i++) {
        int32_t level = i == 0 ? s_viewmodel.cellular_level : s_viewmodel.wifi_level;
        if (s_selfcheck_active) {
            level = 4;
        }
        lv_obj_t *widget;

        uint32_t bit = i == 0 ? STATUSBAR_DIRTY_CELLULAR : STATUSBAR_DIRTY_WIFI;
        if ((dirty & bit) == 0) {
            continue;
        }

        widget = ui_layout_page_bind_widget("statusbar", s_level_icons[i].bind);
        if (widget == NULL || !lv_obj_is_valid(widget)) {
            continue;
        }

        (void)snprintf(path, sizeof(path), "%s/image/%s/light/%s%d%s", ui_asset_root(), subdir,
                       s_level_icons[i].prefix, (int)level, s_level_icons[i].suffix);
        lv_image_set_src(widget, path);
    }
}

/** 按脏位提交展示属性；服务回调已经运行在 UI 消费线程，不再创建定时器。 */
static void render_statusbar(uint32_t dirty)
{
    if (s_page.root == NULL) {
        return;
    }
    refresh_signals(dirty);
    refresh_level_icons(dirty);
    if ((dirty & STATUSBAR_DIRTY_CENTER) != 0) {
        lv_obj_t *ready = ui_layout_page_bind_widget("statusbar", "statusbar.ready");
        lv_obj_t *speed = ui_layout_page_bind_widget("statusbar", "statusbar.speed");
        if (ready != NULL) {
            const bool ready_visible = s_selfcheck_active || s_viewmodel.ready;
            lv_obj_set_hidden(ready, s_viewmodel.show_speed || !ready_visible);
        }
        if (speed != NULL) {
            lv_obj_set_hidden(speed, !s_viewmodel.show_speed);
        }
    }
    if ((dirty & STATUSBAR_DIRTY_SPEED) != 0) {
        lv_obj_t *label = ui_layout_page_bind_widget("statusbar", "statusbar.speed");
        if (label != NULL) {
            lv_label_set_text(label, s_viewmodel.speed_text);
        }
    }
    if ((dirty & STATUSBAR_DIRTY_CLOCK) != 0 && s_viewmodel.clock_text[0] != '\0') {
        lv_obj_t *label = ui_layout_page_bind_widget("statusbar", "statusbar.time");
        if (label != NULL) {
            lv_label_set_text(label, s_viewmodel.clock_text);
        }
    }
}

static void render_changed(void *context)
{
    (void)context;
    render_statusbar(statusbar_viewmodel_take_dirty(&s_viewmodel));
}

void ui_layout_statusbar_set_selfcheck(bool active)
{
    if (s_page.root == NULL || s_selfcheck_active == active) {
        return;
    }
    s_selfcheck_active = active;

    for (size_t i = 0; i < sizeof(s_selfcheck_extra_binds) / sizeof(s_selfcheck_extra_binds[0]);
         i++) {
        lv_obj_t *widget = ui_layout_page_bind_widget("statusbar", s_selfcheck_extra_binds[i]);
        if (widget == NULL) {
            continue;
        }
        if (active) {
            s_selfcheck_extra_visible[i] = !lv_obj_has_flag(widget, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_set_hidden(widget, !(active || s_selfcheck_extra_visible[i]));
    }

    lv_obj_t *charging = ui_layout_page_bind_widget("statusbar", "statusbar.charging");
    if (charging != NULL) {
        if (active) {
            s_selfcheck_charging_x = lv_obj_get_style_x(charging, LV_PART_MAIN);
            const int32_t width = lv_obj_get_style_width(charging, LV_PART_MAIN);
            lv_obj_set_x(charging, s_selfcheck_charging_x - width - 4);
        } else {
            lv_obj_set_x(charging, s_selfcheck_charging_x);
        }
    }

    render_statusbar(((1u << STATUSBAR_INDICATOR_COUNT) - 1u) | STATUSBAR_DIRTY_CENTER |
                     STATUSBAR_DIRTY_CELLULAR | STATUSBAR_DIRTY_WIFI);
}

/** 动态格数图片不在 JSON 的静态主题映射中，主题应用后立即刷新这两个资源。 */
static void theme_changed(ui_layout_theme_t theme, void *context)
{
    (void)theme;
    (void)context;
    refresh_level_icons(STATUSBAR_DIRTY_CELLULAR | STATUSBAR_DIRTY_WIFI);
}

void ui_layout_statusbar_set_center(ui_layout_statusbar_center_t center)
{
    if (center != UI_LAYOUT_STATUSBAR_CENTER_READY && center != UI_LAYOUT_STATUSBAR_CENTER_SPEED) {
        return;
    }
    statusbar_viewmodel_set_speed_visible(&s_viewmodel, center == UI_LAYOUT_STATUSBAR_CENTER_SPEED);
}

int ui_layout_statusbar_init(lv_obj_t *parent)
{
    bool show_speed = s_viewmodel.show_speed;
    if (s_page.root != NULL)
        return 0;
    if (parent == NULL)
        parent = lv_layer_top();
    if (ui_layout_page_create_in(&s_page, "statusbar", parent) == NULL)
        return -1;
    lv_obj_remove_flag(s_page.root, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(s_page.root, LV_OPA_TRANSP, 0);
    statusbar_viewmodel_init(&s_viewmodel);
    s_external_visible = true;
    ui_layout_statusbar_set_center(show_speed ? UI_LAYOUT_STATUSBAR_CENTER_SPEED
                                              : UI_LAYOUT_STATUSBAR_CENTER_READY);
    displayfocusmanager_set_statusbar_callback(page_visibility_changed);
    if (statusbar_viewmodel_start(&s_viewmodel, render_changed, NULL) != 0) {
        ui_layout_statusbar_deinit();
        return -1;
    }
    s_theme_subscription = hcn_theme_subscribe(theme_changed, NULL);
    if (s_theme_subscription < 0) {
        s_theme_subscription = 0;
        ui_layout_statusbar_deinit();
        return -1;
    }
    render_changed(NULL);
    return 0;
}

void ui_layout_statusbar_deinit(void)
{
    s_selfcheck_active = false;
    displayfocusmanager_set_statusbar_callback(NULL);
    statusbar_viewmodel_stop(&s_viewmodel);
    if (s_theme_subscription != 0) {
        hcn_theme_unsubscribe(s_theme_subscription);
        s_theme_subscription = 0;
    }
    ui_layout_page_close(&s_page);
}

void ui_layout_statusbar_set_visible(bool visible)
{
    s_external_visible = visible;
    update_visibility();
}

bool ui_layout_statusbar_is_visible(void)
{
    return s_page.root != NULL && !lv_obj_has_flag(s_page.root, LV_OBJ_FLAG_HIDDEN);
}

int ui_layout_statusbar_set_parent(lv_obj_t *parent)
{
    if (s_page.root == NULL || parent == NULL || !lv_obj_is_valid(parent))
        return -1;
    if (parent == s_page.root)
        return -1;
    for (lv_obj_t *ancestor = parent; ancestor != NULL; ancestor = lv_obj_get_parent(ancestor))
        if (ancestor == s_page.root)
            return -1;
    lv_obj_set_parent(s_page.root, parent);
    return 0;
}

void ui_layout_statusbar_move_foreground(void)
{
    if (s_page.root != NULL)
        lv_obj_move_foreground(s_page.root);
}

void ui_layout_statusbar_set_icon_visible(const char *name, bool visible)
{
    char bind[96];
    lv_obj_t *widget;
    if (name == NULL)
        return;
    if (strcmp(name, "ready") == 0 || strcmp(name, "speed") == 0) {
        bool show_ready = strcmp(name, "ready") == 0 ? visible : !visible;
        ui_layout_statusbar_set_center(show_ready ? UI_LAYOUT_STATUSBAR_CENTER_READY
                                                  : UI_LAYOUT_STATUSBAR_CENTER_SPEED);
        return;
    }
    snprintf(bind, sizeof(bind), "statusbar.%s", name);
    widget = ui_layout_page_bind_widget("statusbar", bind);
    if (s_selfcheck_active) {
        for (size_t i = 0; i < sizeof(s_selfcheck_extra_binds) / sizeof(s_selfcheck_extra_binds[0]);
             i++) {
            if (strcmp(bind, s_selfcheck_extra_binds[i]) == 0) {
                s_selfcheck_extra_visible[i] = visible;
                widget = NULL;
                break;
            }
        }
    }
    if (widget != NULL)
        lv_obj_set_hidden(widget, !visible);
    if (visible && strcmp(name, "charging") == 0)
        ui_layout_statusbar_set_icon_visible("low_battery", false);
    if (visible && strcmp(name, "low_battery") == 0)
        ui_layout_statusbar_set_icon_visible("charging", false);
}

int32_t ui_layout_statusbar_height(void)
{
    return s_page.root != NULL ? lv_obj_get_height(s_page.root) : 0;
}
