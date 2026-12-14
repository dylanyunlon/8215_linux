#include "ui_layout_bt_music.h"
#ifdef HCN_APP_HAVE_BT
#include "ui_layout_page.h"
#include "mvvm/viewmodel/bt_music_viewmodel.h"
#ifdef HCN_APP_HAVE_MUSIC
#include "ui_layout_music_art.h"
static ui_layout_music_art_t art_view;
#endif
#include "displayfocusmanager.h"
#include "hcn_lang.h"
#include "hcn_theme.h"
#include <stdio.h>
#include <string.h>
#include <limits.h>

static ui_layout_page_t page;
static int theme_subscription;
static bool stopping;
static const char *commands[] = {"back", "previous", "play", "next", "volume_toggle", "volume_set"};
static void close_page(void);
static lv_obj_t *widget(const char *member)
{
    char key[64];
    snprintf(key, sizeof(key), "bt_music.%s", member);
    return ui_layout_bind_widget(page.layout, key);
}
static void text(const char *member, const char *value)
{
    lv_obj_t *object = widget(member);
    if (object == NULL || strcmp(lv_label_get_text(object), value) == 0)
        return;
    char key[64];
    snprintf(key, sizeof(key), "bt_music.%s", member);
    (void)ui_layout_set_label_text(page.layout, key, value);
}
static void visible(const char *member, bool shown)
{
    lv_obj_t *object = widget(member);
    if (object != NULL)
        lv_obj_set_hidden(object, !shown);
}
static void refresh(void)
{
    if (page.root == NULL || stopping)
        return;
    const bt_music_viewmodel_t *snapshot = bt_music_viewmodel_get();
    bool connected = snapshot->connected;
#ifdef HCN_APP_HAVE_MUSIC
    ui_layout_music_art_update_bluetooth(&art_view, connected, snapshot->cover_revision);
#endif
    const char *title = connected ? snapshot->title : hcn_get_translation(music_disconnected);
    text("title", connected ? snapshot->album : "");
    text("small_title", connected ? snapshot->album : "");
    text("artist", connected ? snapshot->artist : "");
    text("small_artist", connected ? snapshot->artist : "");
    text("lyric.0", title);
    visible("play", !snapshot->playing);
    visible("pause", snapshot->playing);
    text("position", connected && snapshot->position[0] ? snapshot->position : "00:00");
    text("duration", connected && snapshot->duration[0] ? snapshot->duration : "00:00");
    int duration = snapshot->duration_seconds;
    int position = snapshot->position_seconds;
    lv_bar_set_range(widget("seek"), 0, duration > 0 ? duration : 1);
    lv_bar_set_value(widget("seek"), position, LV_ANIM_OFF);
    lv_obj_t *slider = widget("volume_slider");
    bt_music_viewmodel_refresh_volume();
    if (!lv_obj_has_state(slider, LV_STATE_PRESSED)) {
        if (snapshot->volume_valid) {
            lv_obj_remove_state(slider, LV_STATE_DISABLED);
            lv_slider_set_value(slider, snapshot->volume, LV_ANIM_OFF);
        } else {
            lv_obj_add_state(slider, LV_STATE_DISABLED);
        }
        text("volume_value", snapshot->volume_text);
    } else {
        lv_obj_t *value = widget("volume_value");
        if (value != NULL && slider != NULL)
            lv_label_set_text_fmt(value, "%d", (int)lv_slider_get_value(slider));
    }
}
/** 服务和主题通知均在 UI 线程执行，页面不再固定读取媒体快照。 */
static void media_changed(void *context)
{
    (void)context;
    refresh();
}

static void theme_changed(ui_layout_theme_t theme, void *context)
{
    (void)theme;
    (void)context;
    refresh();
}

static void action(void *user, const char *name, const char *command, lv_event_code_t event,
                   lv_obj_t *object)
{
    (void)user;
    (void)name;
    (void)event;
    if (strcmp(command, "back") == 0) {
        (void)displayfocusmanager_go_home();
        return;
    }
    if (strcmp(command, "volume_toggle") == 0) {
        lv_obj_t *panel = widget("volume_panel");
        visible("volume_panel", lv_obj_has_flag(panel, LV_OBJ_FLAG_HIDDEN));
    } else {
        (void)bt_music_viewmodel_command(command,
                                        strcmp(command, "volume_set") == 0
                                            ? lv_slider_get_value(object) : 0);
    }
    refresh();
}
void ui_layout_bt_music_stop(void)
{
    stopping = page.root != NULL;
#ifdef HCN_APP_HAVE_MUSIC
    ui_layout_music_art_clear(&art_view);
#endif
    bt_music_viewmodel_close();
    hcn_theme_unsubscribe(theme_subscription);
    theme_subscription = 0;
    for (size_t index = 0; index < sizeof(commands) / sizeof(commands[0]); index++)
        ui_layout_page_action_unregister("bt_music", commands[index]);
}
static void root_deleted(lv_event_t *event)
{
    ui_layout_bt_music_stop();
    lv_obj_clean(lv_event_get_target(event));
    close_page();
}
static lv_obj_t *open_page(void)
{
    if (page.root != NULL)
        return stopping ? NULL : page.root;
    for (size_t index = 0; index < sizeof(commands) / sizeof(commands[0]); index++) {
        if (ui_layout_page_action_register("bt_music", commands[index], action, NULL) != 0) {
            ui_layout_bt_music_stop();
            return NULL;
        }
    }
    if (ui_layout_page_create(&page, "bt_music") == NULL) {
        ui_layout_bt_music_stop();
        return NULL;
    }
    stopping = false;
    (void)bt_music_viewmodel_command("activate", 0);
#ifdef HCN_APP_HAVE_MUSIC
    art_view.layout = page.layout;
    art_view.cover_bind = "bt_music.cover";
    art_view.background_bind = "bt_music.background";
    art_view.background_fade_ms = 1000;
#endif
    lv_obj_remove_flag(widget("seek"), LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(page.root, root_deleted, LV_EVENT_DELETE, NULL);
    if (bt_music_viewmodel_open(media_changed, NULL) != 0 ||
        (theme_subscription = hcn_theme_subscribe(theme_changed, NULL)) <= 0) {
        close_page();
        return NULL;
    }
    refresh();
    return page.root;
}
static void close_page(void)
{
    ui_layout_bt_music_stop();
    if (page.root != NULL && lv_obj_is_valid(page.root))
        lv_obj_remove_event_cb(page.root, root_deleted);
    ui_layout_page_close(&page);
    stopping = false;
}
#else
void ui_layout_bt_music_stop(void)
{
}
static lv_obj_t *open_page(void)
{
    return NULL;
}
static void close_page(void)
{
}
#endif
const ui_layout_page_module_t ui_layout_bt_music_module = {"bt_music", open_page, close_page};
