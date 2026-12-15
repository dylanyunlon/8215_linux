#include "ui_layout_launcher.h"
#include "ui_layout_statusbar.h"

#include "displayfocusmanager.h"
#include "hcn_theme.h"
#include "hcn_lang.h"
#include "hcn_ui.h"
#include "ui_layout_page.h"
#include "ui_shared_apps.h"
#include "definition.h"
#include "vehicle_services.h"
#include "mvvm/viewmodel/launcher_viewmodel.h"
#include <media/vs_media.h>
#ifdef HCN_APP_HAVE_MUSIC
#include <media/vs_music.h>
#include "ui_layout_music_art.h"
static ui_layout_music_art_t s_music_art;

#endif
#ifdef HCN_APP_HAVE_BT
#include <bluetooth/vs_bt.h>

#endif

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LAUNCHER_LAYOUT_PAGE "launcher"
#define LAUNCHER_SELFCHECK_HALF_DURATION_MS 1250

static ui_layout_page_t s_launcher_page;
static int s_theme_subscription;
static bool s_actions_registered;
static lv_obj_t *s_settings_button;
static bool s_settings_active;
static char *s_background_restore;
static int s_last_battery_level = -1;
static int32_t s_selfcheck_percent = -1;
static void (*s_selfcheck_finished)(bool completed);
static int s_last_coolant_level = -1;

static launcher_viewmodel_t s_viewmodel;
static int32_t s_media_theme = -1;
static bool s_media_dirty = true;

static lv_obj_t *launcher_widget(const char *member)
{
    char bind[96];
    snprintf(bind, sizeof(bind), "launcher.%s", member);
    return ui_layout_page_bind_widget(LAUNCHER_LAYOUT_PAGE, bind);
}

static void launcher_visible(const char *member, bool visible)
{
    lv_obj_t *widget = launcher_widget(member);
    if (widget != NULL)
        lv_obj_set_hidden(widget, !visible);
}

static void launcher_text(const char *member, const char *text)
{
    lv_obj_t *widget = launcher_widget(member);
    if (widget != NULL && strcmp(lv_label_get_text(widget), text) != 0) {
        lv_label_set_text(widget, text);
    }
}

static void launcher_image(const char *member, const char *filename)
{
    char bind[96];
    char night[192];
    char day[192];
    snprintf(bind, sizeof(bind), "launcher.%s", member);
    snprintf(night, sizeof(night), "@img/default/launcher/%s", filename);
    snprintf(day, sizeof(day), "@img/day/launcher/%s", filename);
    (void)ui_layout_set_image_sources(s_launcher_page.layout, bind, night, day);
}

static void launcher_pressed(const char *member, bool pressed)
{
    lv_obj_t *widget = launcher_widget(member);
    if (widget == NULL)
        return;
    if (pressed)
        lv_obj_add_state(widget, LV_STATE_PRESSED);
    else
        lv_obj_remove_state(widget, LV_STATE_PRESSED);
}

static void launcher_align_units(void)
{
    static const char *pairs[][2] = {
        {"dock.bpm_value", "dock.bpm_unit"},         {"dock.temp_value", "dock.temp_unit"},
        {"dock.battery_value", "dock.battery_unit"}, {"dock.front_value", "dock.front_unit"},
        {"dock.rear_value", "dock.rear_unit"},       {"dock.water_value", "dock.water_unit"},
        {"dock.rpm_value", "dock.rpm_unit"},         {"dock.odo_value", "dock.odo_unit"}};
    for (size_t index = 0; index < sizeof(pairs) / sizeof(pairs[0]); index++) {
        lv_obj_t *value = launcher_widget(pairs[index][0]);
        lv_obj_t *unit = launcher_widget(pairs[index][1]);
        if (value == NULL || unit == NULL)
            continue;
        const lv_font_t *value_font = lv_obj_get_style_text_font(value, LV_PART_MAIN);
        const lv_font_t *unit_font = lv_obj_get_style_text_font(unit, LV_PART_MAIN);
        lv_obj_set_y(unit, lv_obj_get_y(value) + value_font->line_height - value_font->base_line -
                               unit_font->line_height + unit_font->base_line);
        if (strcmp(pairs[index][0], "dock.battery_value") == 0) {
            lv_point_t measured;
            lv_text_get_size(&measured, lv_label_get_text(value), value_font, 0, 0, LV_COORD_MAX,
                             LV_TEXT_FLAG_NONE);
            lv_obj_set_x(unit, lv_obj_get_x(value) + measured.x + 1);
        }
    }
}

/** 视频节点只接收本区域触摸；释放坐标会在适配器内裁剪，避免滑出后持续按下。 */
static void launcher_projection_touch(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_RELEASED &&
        code != LV_EVENT_PRESS_LOST) return;
    lv_indev_t *input = lv_event_get_indev(event);
    if (!input) return;
    lv_point_t point;
    lv_indev_get_point(input, &point);
    (void)launcher_viewmodel_projection_touch(&s_viewmodel,
        code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING, point.x, point.y);
}

static void launcher_projection_region(void)
{
    lv_obj_t *widget = launcher_widget("projection");
    if (!widget) return;
    lv_obj_update_layout(widget);
    lv_area_t bounds;
    lv_obj_get_coords(widget, &bounds);
    const vs_projection_region_t region = {bounds.x1, bounds.y1, lv_area_get_width(&bounds),
                                        lv_area_get_height(&bounds)};
    (void)launcher_viewmodel_projection_region(&s_viewmodel, &region);
    lv_obj_add_flag(widget, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(widget, launcher_projection_touch, LV_EVENT_ALL, NULL);
}

static void launcher_present(void)
{
    bool radio = s_viewmodel.media == LAUNCHER_MEDIA_RADIO;
    bool bt_settings = s_viewmodel.media == LAUNCHER_MEDIA_BT_SETTINGS;
    bool media_playing = s_viewmodel.playing;
    lv_obj_t *speed = launcher_widget("speed");

    launcher_visible("navigation", !s_viewmodel.projection);
    launcher_visible("date", !s_viewmodel.projection);
    launcher_visible("projection", s_viewmodel.projection);
    const vs_projection_snapshot_t *projection = &projection_model_get()->projection;
    const vs_projection_state_t *state = &projection->state;
    launcher_visible("projection_demo", s_viewmodel.projection &&
                     projection->mode == VS_PROJECTION_DEMO);
    const bool status_visible = s_viewmodel.projection_pending || state->phase == VS_PROJECTION_FAILED;
    launcher_visible("projection_status", status_visible && !s_settings_active);
    launcher_text("projection_status", state->phase == VS_PROJECTION_FAILED
        ? "投屏连接失败，请检查手机授权后重试"
        : state->phase == VS_PROJECTION_PREPARING ? "正在准备投屏…" : "正在连接投屏…");
    launcher_visible("media", !s_viewmodel.projection && !bt_settings);
    launcher_visible("bt_settings", !s_viewmodel.projection && bt_settings);
    if (speed != NULL)
        lv_obj_set_x(speed, s_viewmodel.projection ? 932 : 537);
    launcher_pressed("button.link", s_viewmodel.projection && !s_settings_active);
    launcher_pressed("button.music", !s_viewmodel.projection && !s_settings_active &&
                                         s_viewmodel.media == LAUNCHER_MEDIA_MUSIC);
    launcher_pressed("button.radio", !s_viewmodel.projection && !s_settings_active && radio);
    launcher_pressed("button.bt",
                     !s_viewmodel.projection && !s_settings_active &&
                         (bt_settings || s_viewmodel.media == LAUNCHER_MEDIA_BLUETOOTH));
    launcher_visible("radio.band", radio);
    launcher_visible("radio.frequency", radio);
    launcher_visible("radio.unit", radio);
    launcher_visible("media.title", !radio);
    launcher_visible("media.artist", !radio);
    if (s_media_dirty || s_media_theme != hcn_theme_current()) {

        launcher_image("media.play", radio           ? "icon_scan_n.png"
                                     : media_playing ? "icon_pause_n-2.png"
                                                     : "icon_play_n.png");
        if (!s_settings_active) {
            (void)ui_layout_launcher_set_background(
                s_viewmodel.projection ? "@img/default/launcher/wallpaper_projection.png"
                                       : "@img/default/launcher/wallpaper.png",
                s_viewmodel.projection ? "@img/day/launcher/wallpaper_projection.png"
                                       : "@img/day/launcher/wallpaper.png");
        }
        s_media_dirty = false;
        s_media_theme = hcn_theme_current();
        launcher_align_units();
    }
}

/*
 * 媒体切源在一个入口串行处理：停止/静音原音源，再请求目标音源。
 * 仅切换右侧媒体区域；进入全屏页由媒体封面 action 单独处理。
 */

void ui_layout_launcher_update_navigation(const char *arrow, const char *distance, const char *road,
                                          bool visible)
{
    launcher_visible("navigation.prompt", visible);
    launcher_visible("navigation.arrow", visible && arrow != NULL && arrow[0] != '\0');
    if (arrow != NULL && arrow[0] != '\0') {
        (void)ui_layout_set_image_sources(s_launcher_page.layout, "launcher.navigation.arrow",
                                          arrow, arrow);
    }
    launcher_text("navigation.distance", distance != NULL ? distance : "");
    launcher_text("navigation.road", road != NULL ? road : "");
}

void ui_layout_launcher_set_projection_connected(bool connected)
{
    launcher_viewmodel_projection(&s_viewmodel, connected);
}

void ui_layout_launcher_set_status(const char *name, bool visible)
{
    ui_layout_statusbar_set_icon_visible(name, visible);
}

static void launcher_refresh_media(void)
{
    launcher_present();
#ifdef HCN_APP_HAVE_BT
    const vs_bt_snapshot_t *bt = &s_viewmodel.bluetooth->snapshot;
    if (s_viewmodel.media == LAUNCHER_MEDIA_BT_SETTINGS) {
        for (int index = 0; index < 2; ++index) {
            char member[40];
            const char *name = index < bt->paired_count ? bt->paired_devices[index]
                               : index - (int)bt->paired_count < bt->available_count
                                   ? bt->available_devices[index - bt->paired_count]
                                   : "";
            snprintf(member, sizeof(member), "bt.name.%d", index);
            launcher_text(member, name);
            snprintf(member, sizeof(member), "bt.state.%d", index);
            launcher_text(member, name[0] ? hcn_get_translation(launcher_disconnected) : "");
        }
        launcher_image("bt.power", bt->power_on ? "icon_switch_on.png" : "icon_switch_off.png");
    }
#endif
    if (s_viewmodel.media == LAUNCHER_MEDIA_RADIO) {
        launcher_text("radio.frequency", s_viewmodel.frequency);
    } else {
        launcher_text("media.title", s_viewmodel.title[0] ? s_viewmodel.title
                                     : s_viewmodel.media == LAUNCHER_MEDIA_MUSIC
                                         ? hcn_get_translation(launcher_local_music)
                                         : "");
        launcher_text("media.artist", s_viewmodel.artist);
    }
#ifdef HCN_APP_HAVE_MUSIC
    if (s_music_art.layout != NULL) {
#ifdef HCN_APP_HAVE_BT
        if (s_viewmodel.media == LAUNCHER_MEDIA_BLUETOOTH)
            ui_layout_music_art_update_bluetooth(&s_music_art,
                                                 s_viewmodel.media_model->bluetooth.connected,
                                                 s_viewmodel.media_model->bluetooth.cover_revision);
        else
#endif
            ui_layout_music_art_update(&s_music_art, s_viewmodel.media == LAUNCHER_MEDIA_MUSIC &&
                                                             s_viewmodel.media_model->music.selected
                                                         ? s_viewmodel.media_model->music.path
                                                         : NULL);
    }
#endif
    if (s_viewmodel.media == LAUNCHER_MEDIA_RADIO)
        launcher_image("media.cover", "icon_radio_cover_n-2.png");
}

/** 仅在来源事件、首次创建和单位/主题变化时更新车辆展示，不触发媒体快照读取。 */
static void launcher_refresh_dashboard(void)
{
    char test_battery[16];
    char test_coolant[16];
    const char *battery = s_viewmodel.battery;
    const char *coolant = s_viewmodel.coolant;
    int battery_level = s_viewmodel.battery_level;
    int coolant_level = s_viewmodel.coolant_level;
    if (s_selfcheck_percent >= 0) {
        snprintf(test_battery, sizeof(test_battery), "%d", (int)s_selfcheck_percent);
        battery = test_battery;
        battery_level = (s_selfcheck_percent * 8 + 50) / 100;
        snprintf(test_coolant, sizeof(test_coolant), "%d", (int)s_selfcheck_percent);
        coolant = test_coolant;
        coolant_level = battery_level;
    }
    launcher_text("dock.battery_value", battery);
    launcher_text("dock.rpm_value", s_viewmodel.rpm);
    launcher_text("dock.temp_value", s_viewmodel.ambient);
    launcher_text("dock.water_value", coolant);
    launcher_text("dock.odo_value", s_viewmodel.odometer);
    launcher_text("dock.trip_value", s_viewmodel.trip);
    launcher_visible("dock.battery_level", battery_level >= 0);
    launcher_visible("dock.water_level", coolant_level >= 0);
    char image[64];
    if (battery_level >= 0 && s_last_battery_level != battery_level) {
        snprintf(image, sizeof(image), "icon_battery_%d_n.png", battery_level);
        launcher_image("dock.battery_level", image);
    }
    if (coolant_level >= 0 && s_last_coolant_level != coolant_level) {
        snprintf(image, sizeof(image), "icon_temperature_%d_n.png", coolant_level);
        launcher_image("dock.water_level", image);
    }
    s_last_battery_level = battery_level;
    s_last_coolant_level = coolant_level;
    launcher_text("dock.bpm_value", "");
    launcher_text("dock.front_value", "");
    launcher_text("dock.rear_value", "");
    launcher_align_units();
}

static void launcher_refresh_speed(void)
{
    const vehicle_model_t *vehicle = s_viewmodel.vehicle;
    const bool moving = vehicle != NULL && vehicle->valid[VS_SIGNAL_SPEED] &&
                        vehicle->signals[VS_SIGNAL_SPEED] > 0;
    if (s_selfcheck_percent >= 0 && !moving) {
        int32_t speed = s_selfcheck_percent * SPEED_MAX / 100;
        if (strcmp(s_viewmodel.speed_unit, "mph") == 0) {
            speed = speed * 62137 / 100000;
        }
        char text[16];
        snprintf(text, sizeof(text), "%d", (int)speed);
        launcher_text("speed.value", text);
    } else {
        launcher_text("speed.value", s_viewmodel.speed);
    }
    launcher_text("speed.unit", s_viewmodel.speed_unit);
}

static void launcher_set_selfcheck_progress(int32_t percent)
{
    if (s_launcher_page.root == NULL || percent == s_selfcheck_percent || percent < -1 ||
        percent > 100) {
        return;
    }
    s_selfcheck_percent = percent;
    launcher_refresh_speed();
    launcher_refresh_dashboard();
}

static void launcher_selfcheck_step(void *context, int32_t percent)
{
    (void)context;
    launcher_set_selfcheck_progress(percent);
}

static void launcher_selfcheck_finish(bool completed)
{
    void (*finished)(bool completed) = s_selfcheck_finished;
    s_selfcheck_finished = NULL;
    launcher_set_selfcheck_progress(-1);
    finished(completed);
}

static void launcher_selfcheck_anim_completed(lv_anim_t *animation)
{
    (void)animation;
    launcher_selfcheck_finish(true);
}

void ui_layout_launcher_start_selfcheck(void (*finished)(bool completed))
{
    if (finished == NULL || s_selfcheck_finished != NULL) {
        return;
    }
    if (s_launcher_page.root == NULL) {
        finished(false);
        return;
    }

    s_selfcheck_finished = finished;
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, &s_launcher_page);
    lv_anim_set_exec_cb(&animation, launcher_selfcheck_step);
    lv_anim_set_values(&animation, 0, 100);
    lv_anim_set_duration(&animation, LAUNCHER_SELFCHECK_HALF_DURATION_MS);
    lv_anim_set_reverse_duration(&animation, LAUNCHER_SELFCHECK_HALF_DURATION_MS);
    lv_anim_set_completed_cb(&animation, launcher_selfcheck_anim_completed);
    if (lv_anim_start(&animation) == NULL) {
        launcher_selfcheck_finish(true);
    }
}

static void launcher_refresh_clock(void)
{
    launcher_text("date", s_viewmodel.date);
}

/** Model/VM 已转换数据，View 仅提交对应变化组。 */
static void launcher_changed(unsigned changes, void *context)
{
    (void)context;
    if (changes & LAUNCHER_CHANGED_VEHICLE) {
        launcher_refresh_speed();
        launcher_refresh_dashboard();
    }
    if (changes & LAUNCHER_CHANGED_CLOCK)
        launcher_refresh_clock();
    if (changes &
        (LAUNCHER_CHANGED_MEDIA | LAUNCHER_CHANGED_BLUETOOTH | LAUNCHER_CHANGED_PRESENTATION)) {
        s_media_dirty = true;
        launcher_refresh_media();
    }
}

static void launcher_theme_changed(ui_layout_theme_t theme, void *context)
{
    (void)theme;
    (void)context;
    launcher_refresh_dashboard();
    launcher_refresh_media();
}

static void launcher_status_stop(void)
{
    launcher_viewmodel_stop(&s_viewmodel);
    hcn_theme_unsubscribe(s_theme_subscription);
    s_theme_subscription = 0;
}

static int launcher_status_start(void)
{
    s_last_battery_level = s_last_coolant_level = -1;
    int result = launcher_viewmodel_start(&s_viewmodel, launcher_changed, NULL);
    if (result != 0)
        return result;
    s_theme_subscription = hcn_theme_subscribe(launcher_theme_changed, NULL);
    if (s_theme_subscription <= 0) {
        launcher_status_stop();
        return -1;
    }
    launcher_changed(LAUNCHER_CHANGED_ALL, NULL);
    return 0;
}

int ui_layout_launcher_set_background(const char *src, const char *day_src)
{
    return ui_layout_set_image_sources(s_launcher_page.layout, "launcher.background", src, day_src);
}

static void launcher_set_main_content_hidden(bool hidden)
{
    lv_obj_t *content = ui_layout_page_bind_widget(LAUNCHER_LAYOUT_PAGE, "launcher.main_content");
    if (content != NULL && lv_obj_is_valid(content))
        lv_obj_set_hidden(content, hidden);
}

static void launcher_update_settings_button(bool active)
{
    if (s_settings_button == NULL || !lv_obj_is_valid(s_settings_button)) {
        s_settings_button = NULL;
        return;
    }

    if (active) {
        lv_obj_add_state(s_settings_button, LV_STATE_PRESSED);
    } else {
        lv_obj_remove_state(s_settings_button, LV_STATE_PRESSED);
    }
}

static void launcher_set_settings_active(bool active)
{
    if (active != s_settings_active) {
        if (active) {
            const ui_layout_node_t *node =
                ui_layout_page_bind_node(LAUNCHER_LAYOUT_PAGE, "launcher.background");
            if (node != NULL && node->src != NULL) {
                const char *day =
                    (node->themes[UI_LAYOUT_THEME_DAY].props & UI_LAYOUT_THEME_SRC) != 0u
                        ? node->themes[UI_LAYOUT_THEME_DAY].src
                        : node->src;
                size_t source_size = strlen(node->src) + 1u;
                size_t day_size = strlen(day) + 1u;
                s_background_restore = lv_malloc(source_size + day_size);
                if (s_background_restore != NULL) {
                    memcpy(s_background_restore, node->src, source_size);
                    memcpy(s_background_restore + source_size, day, day_size);
                    if (ui_layout_launcher_set_background(
                            "@img/default/setting/wallpaper_setting.png",
                            "@img/day/setting/wallpaper_setting.png") != 0) {
                        lv_free(s_background_restore);
                        s_background_restore = NULL;
                    }
                }
            }
        } else if (s_background_restore != NULL) {
            (void)ui_layout_launcher_set_background(
                s_background_restore, s_background_restore + strlen(s_background_restore) + 1u);
            lv_free(s_background_restore);
            s_background_restore = NULL;
        }
        s_settings_active = active;
    }
    if (active) (void)launcher_viewmodel_projection_hide(&s_viewmodel);
    launcher_set_main_content_hidden(active);
    launcher_update_settings_button(active);
    s_media_dirty = true;
    launcher_present();
}

static void launcher_home_focus_changed(app_id_t app_id, bool focused, void *user_data)
{
    (void)app_id;
    (void)user_data;
    if (!focused) (void)launcher_viewmodel_projection_hide(&s_viewmodel);
}

static void launcher_settings_focus_changed(app_id_t app_id, bool focused, void *user_data)
{
    (void)user_data;

    if (app_id == APP_SETTINGS) {
        launcher_set_settings_active(focused);
    }
}

static int launcher_open_settings_panel(void)
{
    lv_obj_t *screen = lv_screen_active();
    const int32_t w = 1100;
    const int32_t h = 330;
    int32_t screen_w = screen != NULL ? lv_obj_get_width(screen) : w;
    int32_t screen_h = screen != NULL ? lv_obj_get_height(screen) : h;
    hcn_page_region_t region = {
        .parent = screen,
        .x = screen_w >= 1198 ? 98 : (screen_w - w) / 2,
        .y = screen_h >= 404 ? 62 : (screen_h - h) / 2,
        .w = w,
        .h = h,
    };

    if (region.x < 0) {
        region.x = 0;
    }
    if (region.y < 0) {
        region.y = 0;
    }
    launcher_set_settings_active(true);
    int ret = displayfocusmanager_open_app_in_region(APP_SETTINGS, &region);
    if (ret != APP_OK)
        launcher_set_settings_active(false);
    return ret;
}

static const char *s_launcher_actions[] = {
    "open_settings",    "open_dvr",         "toggle_projection", "select_music", "select_radio",
    "select_bluetooth", "media_fullscreen", "media_previous",    "media_next",   "media_play",
    "bt_power",         "bt_connect_0",     "bt_connect_1"};

static void launcher_action_handler(void *user, const char *page, const char *action,
                                    lv_event_code_t event, lv_obj_t *widget)
{
    (void)user;
    if (!page || !action || strcmp(page, LAUNCHER_LAYOUT_PAGE) != 0 || event != LV_EVENT_CLICKED)
        return;
    if (strcmp(action, "open_settings") == 0) {
        bool close_settings = displayfocusmanager_get_current_app() == APP_SETTINGS;
        s_settings_button = widget;
        int result = close_settings ? displayfocusmanager_close_current_app()
                                    : launcher_open_settings_panel();
        if (result == APP_OK)
            launcher_set_settings_active(!close_settings);
        return;
    }
    if (s_settings_active && strcmp(action, "open_dvr") != 0 &&
        displayfocusmanager_close_current_app() != APP_OK)
        return;
    if (strcmp(action, "open_dvr") == 0) {
        (void)displayfocusmanager_open_app(APP_DVR);
    } else if (strcmp(action, "media_fullscreen") == 0) {
        if (s_viewmodel.media == LAUNCHER_MEDIA_RADIO)
            (void)displayfocusmanager_open_app(APP_RADIO);
#ifdef HCN_APP_HAVE_MUSIC
        else if (s_viewmodel.media == LAUNCHER_MEDIA_MUSIC)
            (void)displayfocusmanager_open_app(APP_MUSIC);
#endif
#ifdef HCN_APP_HAVE_BT
        else if (s_viewmodel.media == LAUNCHER_MEDIA_BLUETOOTH)
            (void)displayfocusmanager_open_app(APP_BT_MUSIC);
#endif
    } else {
        int result = launcher_viewmodel_command(&s_viewmodel, action);
        if (result != 0)
            LV_LOG_WARN("launcher command %s failed: %d", action, result);
    }
}

static void launcher_actions_unregister(void)
{
    if (!s_actions_registered)
        return;
    for (size_t index = 0; index < sizeof(s_launcher_actions) / sizeof(s_launcher_actions[0]);
         index++) {
        (void)ui_layout_page_action_unregister(LAUNCHER_LAYOUT_PAGE, s_launcher_actions[index]);
    }
    displayfocusmanager_unregister_focus_callback(APP_SETTINGS);
    displayfocusmanager_unregister_focus_callback(APP_HOME);
    s_actions_registered = false;
}

static int launcher_actions_register(void)
{
    if (s_actions_registered)
        return 0;
    s_actions_registered = true;
    for (size_t index = 0; index < sizeof(s_launcher_actions) / sizeof(s_launcher_actions[0]);
         index++) {
        if (ui_layout_page_action_register(LAUNCHER_LAYOUT_PAGE, s_launcher_actions[index],
                                           launcher_action_handler, NULL) != 0) {
            launcher_actions_unregister();
            return -1;
        }
    }
    displayfocusmanager_register_focus_callback(APP_HOME, launcher_home_focus_changed, NULL);
    displayfocusmanager_register_focus_callback(APP_SETTINGS, launcher_settings_focus_changed,
                                                NULL);
    return 0;
}

static lv_obj_t *launcher_module_open(void)
{
    lv_obj_t *root;

    if (launcher_actions_register() != 0) {
        LV_LOG_ERROR("launcher actions unavailable");
        return NULL;
    }
    root = ui_layout_page_create(&s_launcher_page, LAUNCHER_LAYOUT_PAGE);
    if (root == NULL) {
        launcher_actions_unregister();
        return NULL;
    }
#ifdef HCN_APP_HAVE_MUSIC
    s_music_art.layout = s_launcher_page.layout;
    s_music_art.cover_bind = "launcher.media.cover";
#endif
    s_media_dirty = true;
    s_media_theme = -1;
    if (launcher_status_start() != 0) {
        launcher_status_stop();
        ui_layout_page_close(&s_launcher_page);
        launcher_actions_unregister();
        return NULL;
    }
    launcher_projection_region();
    return root;
}

static void launcher_module_close(void)
{
    if (s_selfcheck_finished != NULL) {
        lv_anim_delete(&s_launcher_page, launcher_selfcheck_step);
        launcher_selfcheck_finish(false);
    }
    launcher_status_stop();
#ifdef HCN_APP_HAVE_MUSIC
    ui_layout_music_art_clear(&s_music_art);
    s_music_art.layout = NULL;
#endif
    s_settings_button = NULL;
    ui_layout_page_close(&s_launcher_page);
    lv_free(s_background_restore);
    s_background_restore = NULL;
    s_settings_active = false;
    launcher_actions_unregister();
}

const ui_layout_page_module_t ui_layout_launcher_module = {
    LAUNCHER_LAYOUT_PAGE, launcher_module_open, launcher_module_close};
