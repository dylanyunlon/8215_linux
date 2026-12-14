#include "ui_layout_music.h"
#ifdef HCN_APP_HAVE_MUSIC
#include "ui_layout_music_art.h"
#include "mvvm/viewmodel/music_viewmodel.h"
#include "displayfocusmanager.h"
#include "hcn_lang.h"
#include "hcn_theme.h"
#include <stdio.h>
#include <string.h>
#include <limits.h>

static ui_layout_page_t page;
static int theme_subscription;
static bool dragging, stopping, updating_list;
static ui_layout_music_art_t art_view;
static int row_step;
static const char *commands[] = {"back",         "play",          "previous",    "next",
                                 "seek_start",   "seek_preview",  "seek_commit", "seek_back",
                                 "seek_forward", "select_track",  "list_open",   "list_close",
                                 "mode",         "volume_toggle", "volume_set"};
static void music_close(void);

static lv_obj_t *widget(const char *member)
{
    char key[64];
    snprintf(key, sizeof(key), "music.%s", member);
    return ui_layout_bind_widget(page.layout, key);
}
static void visible(const char *member, bool shown)
{
    lv_obj_t *object = widget(member);
    if (object != NULL)
        lv_obj_set_hidden(object, !shown);
}
static void label(const char *member, const char *text)
{
    lv_obj_t *object = widget(member);
    if (object == NULL || strcmp(lv_label_get_text(object), text) == 0)
        return;
    char key[64];
    snprintf(key, sizeof(key), "music.%s", member);
    (void)ui_layout_set_label_text(page.layout, key, text);
}
/** 列表复用六行控件，VM 持有目录版本与查询结果；滚动期间保留可视偏移。 */
static void refresh_list(void)
{
    lv_obj_t *scroll = widget("list");
    if (scroll == NULL || updating_list || row_step <= 0)
        return;
    updating_list = true;
    music_viewmodel_set_offset(lv_obj_get_scroll_y(scroll) / row_step);
    const music_viewmodel_t *state = music_viewmodel_get();
    int extent = state->count > INT_MAX / row_step ? INT_MAX : state->count * row_step;
    lv_obj_t *spacer = widget("list.extent");
    if (spacer != NULL)
        lv_obj_set_height(spacer, extent > 0 ? extent : 1);
    for (int slot = 0; slot < 6; slot++) {
        char member[48], number[24];
        snprintf(member, sizeof(member), "row.%d", slot);
        lv_obj_t *row = widget(member);
        if (row == NULL)
            continue;
        lv_obj_set_hidden(row, slot >= state->track_count);
        if (slot >= state->track_count)
            continue;
        int index = state->tracks[slot].index;
        lv_obj_set_y(row, index > INT_MAX / row_step ? INT_MAX : index * row_step);
        bool selected = index == state->selected;
        snprintf(number, sizeof(number), "%d", index + 1);
        snprintf(member, sizeof(member), "row.%d.number", slot);
        label(member, selected ? "" : number);
        snprintf(member, sizeof(member), "row.%d.title", slot);
        label(member, state->tracks[slot].title);
        snprintf(member, sizeof(member), "row.%d.playing", slot);
        visible(member, selected);
    }
    updating_list = false;
}
static void scroll_changed(lv_event_t *event)
{
    (void)event;
    if (!stopping && page.root != NULL && !updating_list)
        refresh_list();
}
static void refresh(void)
{
    if (page.root == NULL || stopping)
        return;
    const music_viewmodel_t *snapshot = music_viewmodel_get();
    const char *title = snapshot->title[0] ? snapshot->title : hcn_get_translation(music_no_track);
    label("title", title);
    label("small_title", title);
    label("artist", snapshot->artist);
    label("small_artist", snapshot->artist);
    visible("list.empty", snapshot->count == 0);
    label("list.empty",
          hcn_get_translation(snapshot->scanning                     ? music_scanning
                              : snapshot->error ? music_error
                                                                    : music_no_track));
    refresh_list();
    bool playing = snapshot->playing;
    visible("play", !playing);
    visible("pause", playing);
    for (int mode = 0; mode < 4; mode++) {
        char member[24];
        snprintf(member, sizeof(member), "mode_%d", mode);
        visible(member, mode == snapshot->mode);
    }
    lv_obj_t *seek = widget("seek");
    if (!dragging) {
        if (seek != NULL) {
            lv_slider_set_range(seek, 0, snapshot->duration_ms > 0 ? snapshot->duration_ms : 1);
            lv_slider_set_value(seek, snapshot->position_ms, LV_ANIM_OFF);
        }
        label("position", snapshot->position);
    }
    label("duration", snapshot->duration);
    for (int slot = 0; slot < 5; slot++) {
        char member[24];
        snprintf(member, sizeof(member), "lyric.%d", slot);
        label(member, snapshot->has_lyrics ? snapshot->lyrics[slot]
                      : slot == 2 ? hcn_get_translation(music_no_lyrics) : "");
    }
    music_viewmodel_refresh_volume();
    lv_obj_t *slider = widget("volume_slider");
    if (slider != NULL && !lv_obj_has_state(slider, LV_STATE_PRESSED)) {
        if (snapshot->volume_valid) {
            lv_obj_remove_state(slider, LV_STATE_DISABLED);
            lv_slider_set_value(slider, snapshot->volume, LV_ANIM_OFF);
        } else {
            lv_obj_add_state(slider, LV_STATE_DISABLED);
        }
        label("volume_value", snapshot->volume_text);
    } else {
        lv_obj_t *value = widget("volume_value");
        if (value != NULL && slider != NULL)
            lv_label_set_text_fmt(value, "%d", (int)lv_slider_get_value(slider));
    }
    ui_layout_music_art_update(&art_view, snapshot->path);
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
    if (strcmp(command, "list_open") == 0)
        visible("list_panel", true);
    else if (strcmp(command, "list_close") == 0)
        visible("list_panel", false);
    else if (strcmp(command, "volume_toggle") == 0) {
        lv_obj_t *panel = widget("volume_panel");
        visible("volume_panel", panel != NULL && lv_obj_has_flag(panel, LV_OBJ_FLAG_HIDDEN));
    } else if (strcmp(command, "select_track") == 0) {
        for (int slot = 0; slot < 6; slot++) {
            char member[24];
            snprintf(member, sizeof(member), "row.%d", slot);
            if (object == widget(member)) {
                (void)music_viewmodel_command(command, slot);
                break;
            }
        }
    } else if (strcmp(command, "seek_start") == 0)
        dragging = true;
    else if (strcmp(command, "seek_preview") == 0 && dragging)
        label("position", music_viewmodel_preview(lv_slider_get_value(object)));
    else if (strcmp(command, "seek_commit") == 0) {
        if (dragging) {
            dragging = false;
            (void)music_viewmodel_command(command, lv_slider_get_value(object));
        }
    } else {
        (void)music_viewmodel_command(command,
                                     strcmp(command, "volume_set") == 0
                                         ? lv_slider_get_value(object) : 0);
    }
    refresh();
}
void ui_layout_music_stop(void)
{
    stopping = page.root != NULL;
    music_viewmodel_close();
    hcn_theme_unsubscribe(theme_subscription);
    theme_subscription = 0;
    for (size_t index = 0; index < sizeof(commands) / sizeof(commands[0]); index++)
        ui_layout_page_action_unregister("music", commands[index]);
    ui_layout_music_art_clear(&art_view);
}
static void root_deleted(lv_event_t *event)
{
    ui_layout_music_stop();
    lv_obj_clean(lv_event_get_target(event));
    music_close();
}
static lv_obj_t *music_open(void)
{
    if (page.root != NULL)
        return stopping ? NULL : page.root;
    for (size_t index = 0; index < sizeof(commands) / sizeof(commands[0]); index++) {
        if (ui_layout_page_action_register("music", commands[index], action, NULL) != 0) {
            ui_layout_music_stop();
            return NULL;
        }
    }
    if (ui_layout_page_create(&page, "music") == NULL) {
        ui_layout_music_stop();
        return NULL;
    }
    /* 与 Launcher 共用 VS 媒体会话；进入全屏即激活媒体，不等待首次点击播放。 */
    if (music_viewmodel_command("activate", 0) != 0) {
        music_close();
        return NULL;
    }
    memset(&art_view, 0, sizeof(art_view));
    art_view.layout = page.layout;
    art_view.cover_bind = "music.cover";
    art_view.background_bind = "music.background";
    art_view.background_fade_ms = 1000;
    const ui_layout_node_t *first = ui_layout_bind_node(page.layout, "music.row.0");
    const ui_layout_node_t *second = ui_layout_bind_node(page.layout, "music.row.1");
    if (first == NULL || second == NULL || second->y <= first->y) {
        music_close();
        return NULL;
    }
    row_step = second->y - first->y;
    updating_list = stopping = dragging = false;
    lv_obj_t *seek = widget("seek");
    lv_obj_set_style_bg_opa(seek, 0, LV_PART_KNOB);
    lv_obj_set_ext_click_area(seek, 16);
    lv_obj_add_event_cb(widget("list"), scroll_changed, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(page.root, root_deleted, LV_EVENT_DELETE, NULL);
    if (music_viewmodel_open(media_changed, NULL) != 0 ||
        (theme_subscription = hcn_theme_subscribe(theme_changed, NULL)) <= 0) {
        music_close();
        return NULL;
    }
    refresh();
    return page.root;
}
static void music_close(void)
{
    ui_layout_music_stop();
    if (page.root != NULL && lv_obj_is_valid(page.root))
        lv_obj_remove_event_cb(page.root, root_deleted);
    ui_layout_page_close(&page);
    art_view.layout = NULL;
    stopping = false;
}
#else
void ui_layout_music_stop(void)
{
}
static lv_obj_t *music_open(void)
{
    return NULL;
}
static void music_close(void)
{
}
#endif
const ui_layout_page_module_t ui_layout_music_module = {"music", music_open, music_close};
