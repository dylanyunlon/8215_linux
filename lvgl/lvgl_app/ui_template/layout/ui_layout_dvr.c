#include "ui_layout_dvr.h"
#include "ui_layout_page.h"
#include "dvr_logic.h"
#include "dvr_view.h"
#include "displayfocusmanager.h"
#include "hcn_lang.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static ui_layout_page_t s_page;
static lv_obj_t *s_preview_image;
static lv_draw_buf_t *s_pixels;
static bool s_stopping;
static bool s_running;
static dvr_sub_e s_visible;
static int s_setting_focus;
static int s_format_focus;
static bool s_repositioning;
static int s_list_count;
static int s_list_offset;
static int s_row_height;

typedef struct {
    const char *name;
    dvr_click_e click;
    int index;
} dvr_action_t;

static const dvr_action_t s_actions[] = {
    {"back", DVR_CLICK_PREVIEW, -1},      {"preview", DVR_CLICK_PREVIEW, 0},
    {"dock.0", DVR_CLICK_DOCK, 0},        {"dock.1", DVR_CLICK_DOCK, 1},
    {"dock.2", DVR_CLICK_DOCK, 2},        {"dock.3", DVR_CLICK_DOCK, 3},
    {"camera.0", DVR_CLICK_CAM, 0},       {"camera.1", DVR_CLICK_CAM, 1},
    {"camera.2", DVR_CLICK_CAM, 2},       {"tab.0", DVR_CLICK_TAB_LEFT, 0},
    {"tab.1", DVR_CLICK_TAB_RIGHT, 0},    {"row.0", DVR_CLICK_ROW, 0},
    {"row.1", DVR_CLICK_ROW, 1},          {"row.2", DVR_CLICK_ROW, 2},
    {"row.3", DVR_CLICK_ROW, 3},          {"row.4", DVR_CLICK_ROW, 4},
    {"row.5", DVR_CLICK_ROW, 5},          {"row.6", DVR_CLICK_ROW, 6},
    {"play.0", DVR_CLICK_ROW_PLAY, 0},    {"play.1", DVR_CLICK_ROW_PLAY, 1},
    {"play.2", DVR_CLICK_ROW_PLAY, 2},    {"play.3", DVR_CLICK_ROW_PLAY, 3},
    {"play.4", DVR_CLICK_ROW_PLAY, 4},    {"play.5", DVR_CLICK_ROW_PLAY, 5},
    {"play.6", DVR_CLICK_ROW_PLAY, 6},    {"delete.0", DVR_CLICK_ROW_DEL, 0},
    {"delete.1", DVR_CLICK_ROW_DEL, 1},   {"delete.2", DVR_CLICK_ROW_DEL, 2},
    {"delete.3", DVR_CLICK_ROW_DEL, 3},   {"delete.4", DVR_CLICK_ROW_DEL, 4},
    {"delete.5", DVR_CLICK_ROW_DEL, 5},   {"delete.6", DVR_CLICK_ROW_DEL, 6},
    {"setting.0", DVR_CLICK_SET_ROW, 0},  {"setting.1", DVR_CLICK_SET_ROW, 1},
    {"setting.2", DVR_CLICK_SET_ROW, 2},  {"setting.3", DVR_CLICK_SET_ROW, 3},
    {"loop.0", DVR_CLICK_SET_LOOP, 0},    {"loop.1", DVR_CLICK_SET_LOOP, 1},
    {"loop.2", DVR_CLICK_SET_LOOP, 2},    {"format.0", DVR_CLICK_SET_FMT, 0},
    {"format.1", DVR_CLICK_SET_FMT, 1},   {"confirm", DVR_CLICK_POPUP_OK, 0},
    {"cancel", DVR_CLICK_POPUP_CANCEL, 0}};

lv_obj_t *ui_layout_dvr_widget(const char *member, ui_layout_type_t type)
{
    char bind[80];
    const ui_layout_node_t *node;
    snprintf(bind, sizeof(bind), "dvr.%s", member);
    ui_layout_t *layout = s_page.layout;
    node = ui_layout_bind_node(layout, bind);
    if (node == NULL)
        return NULL;
    if (type == UI_LAYOUT_TYPE_LABEL && node->type == UI_LAYOUT_TYPE_BUTTON)
        return ui_layout_bind_button_label(layout, bind);
    return node->type == type ? ui_layout_bind_widget(layout, bind) : NULL;
}

static lv_obj_t *widget(const char *member)
{
    char bind[80];
    snprintf(bind, sizeof(bind), "dvr.%s", member);
    lv_obj_t *object = ui_layout_bind_widget(s_page.layout, bind);
    return object;
}

static void visible(const char *member, bool show)
{
    lv_obj_t *object = widget(member);
    if (object == NULL)
        return;
    if (show)
        lv_obj_remove_flag(object, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
}

static void text(const char *member, const char *value)
{
    lv_obj_t *label = ui_layout_dvr_widget(member, UI_LAYOUT_TYPE_LABEL);
    if (label == NULL)
        return;
    char bind[80];
    snprintf(bind, sizeof(bind), "dvr.%s", member);
    if (ui_layout_set_label_text(s_page.layout, bind, value) == 0)
        return;
    lv_label_set_text(label, value != NULL ? value : "");
}

static void focus(const char *member, bool selected)
{
    lv_obj_t *object = widget(member);
    lv_obj_t *label = ui_layout_dvr_widget(member, UI_LAYOUT_TYPE_LABEL);
    if (object == NULL)
        return;
    if (selected)
        lv_obj_add_state(object, LV_STATE_FOCUSED);
    else
        lv_obj_remove_state(object, LV_STATE_FOCUSED);
    if (label != NULL)
        lv_obj_set_style_text_color(
            label, lv_color_hex(selected ? DVR_COLOR_TEXT_SEL : DVR_COLOR_TEXT), 0);
}

static void focus_group(const char *group, int count, int selected)
{
    char member[64];
    for (int index = 0; index < count; ++index) {
        snprintf(member, sizeof(member), "%s.%d", group, index);
        focus(member, index == selected);
    }
}

void dvr_view_show_sub(dvr_sub_e sub)
{
    if (sub == DVR_SUB_POPUP) {
        visible("popup", true);
        return;
    }
    bool preview = sub == DVR_SUB_MAIN || sub == DVR_SUB_CAM_SW || sub == DVR_SUB_PLAYBACK;
    lv_obj_t *area = widget("preview");
    const ui_layout_node_t *node = ui_layout_page_bind_node("dvr", "dvr.preview");
    visible("main", preview);
    visible("dock", sub == DVR_SUB_MAIN);
    visible("camera_dock", sub == DVR_SUB_CAM_SW);
    visible("idle", sub == DVR_SUB_LIST_SEL);
    visible("files", sub == DVR_SUB_LIST || sub == DVR_SUB_LIST_ACT);
    visible("settings", sub == DVR_SUB_SETTING || sub == DVR_SUB_SET_EDIT);
    visible("popup", sub == DVR_SUB_POPUP);
    s_visible = sub;
    dvr_view_fmt_sel(s_format_focus);
    if (area != NULL && node != NULL) {
        lv_obj_set_height(area, sub == DVR_SUB_PLAYBACK ? lv_obj_get_height(lv_obj_get_parent(area))
                                                        : (int32_t)node->h);
        lv_obj_t *hint = widget("preview.hint");
        if (hint != NULL)
            lv_obj_center(hint);
        lv_obj_t *background = widget("preview.background");
        if (background != NULL)
            lv_obj_set_height(background, lv_obj_get_height(area));
        if (s_preview_image != NULL)
            lv_obj_center(s_preview_image);
    }
}

bool dvr_view_preview_rect(int *x, int *y, int *width, int *height)
{
    lv_area_t coords;
    lv_obj_t *area = widget("preview");
    if (area == NULL)
        return false;
    lv_obj_update_layout(area);
    lv_obj_get_coords(area, &coords);
    *x = coords.x1;
    *y = coords.y1;
    *width = lv_area_get_width(&coords);
    *height = lv_area_get_height(&coords);
    return *width > 0 && *height > 0;
}

void dvr_view_dock_focus(int index)
{
    focus_group("dock", 4, index);
    focus_group("dock.icon", 4, index);
}
void dvr_view_cam_focus(int index)
{
    focus_group("camera", 3, index);
}
void dvr_view_tab_focus(int right)
{
    focus_group("idle.tab", 2, right);
    focus_group("files.tab", 2, right);
}
void dvr_view_set_focus(int row)
{
    char member[64];
    s_setting_focus = row;
    focus_group("setting.select", DVR_SET_ROW_NUM, row);
    dvr_view_fmt_sel(s_format_focus);
    for (int index = 0; index < DVR_SET_ROW_NUM; ++index) {
        snprintf(member, sizeof(member), "setting.title.%d", index);
        lv_obj_t *label = ui_layout_dvr_widget(member, UI_LAYOUT_TYPE_LABEL);
        if (label != NULL)
            lv_obj_set_style_text_color(
                label, lv_color_hex(index == row ? DVR_COLOR_TEXT_SEL : DVR_COLOR_TEXT), 0);
    }
}
void dvr_view_loop_sel(int value)
{
    focus_group("loop", 3, value);
}
void dvr_view_fmt_sel(int value)
{
    s_format_focus = value;
    focus_group("format", 2,
                s_visible == DVR_SUB_SET_EDIT && s_setting_focus == DVR_SET_ROW_FORMAT ? value
                                                                                       : -1);
}
void dvr_view_popup_focus(int value)
{
    focus("popup.ok", value == 0);
    focus("popup.cancel", value == 1);
}

void dvr_view_row_focus(int selected)
{
    char member[64];
    for (int index = 0; index < DVR_LIST_ROW_N; ++index) {
        snprintf(member, sizeof(member), "row.select.%d", index);
        focus(member, index == selected);
        snprintf(member, sizeof(member), "row.name.%d", index);
        lv_obj_t *label = ui_layout_dvr_widget(member, UI_LAYOUT_TYPE_LABEL);
        if (label != NULL)
            lv_obj_set_style_text_color(
                label, lv_color_hex(index == selected ? DVR_COLOR_FOCUS : DVR_COLOR_TEXT), 0);
        snprintf(member, sizeof(member), "row.play.%d", index);
        focus(member, false);
        snprintf(member, sizeof(member), "row.delete.%d", index);
        focus(member, false);
    }
}

void dvr_view_row_action(int index, int del)
{
    char member[64];
    snprintf(member, sizeof(member), "row.play.%d", index);
    focus(member, del == 0);
    snprintf(member, sizeof(member), "row.delete.%d", index);
    focus(member, del != 0);
}

void dvr_view_list_position(int count, int offset)
{
    lv_obj_t *extent = widget("files.extent");
    lv_obj_t *scroll = widget("files.scroll");
    char member[64];
    s_repositioning = true;
    s_list_count = count;
    s_list_offset = offset;
    if (extent != NULL)
        lv_obj_set_height(extent, count > 0 ? count * s_row_height : 1);
    for (int index = 0; index < DVR_LIST_ROW_N; ++index) {
        snprintf(member, sizeof(member), "row.%d", index);
        lv_obj_t *row = widget(member);
        if (row != NULL)
            lv_obj_set_y(row, (index + offset) * s_row_height);
    }
    if (scroll != NULL) {
        lv_obj_update_layout(scroll);
        int position = lv_obj_get_scroll_y(scroll);
        if (position < offset * s_row_height || position >= (offset + 1) * s_row_height)
            lv_obj_scroll_to_y(scroll, offset * s_row_height, LV_ANIM_OFF);
    }
    s_repositioning = false;
}

void dvr_view_list_fill(const dvr_view_item_t *items, int count)
{
    char member[64];
    for (int index = 0; index < DVR_LIST_ROW_N; ++index) {
        bool present = items != NULL && index < count && items[index].name[0] != '\0';
        snprintf(member, sizeof(member), "row.%d", index);
        visible(member, present);
        snprintf(member, sizeof(member), "row.name.%d", index);
        text(member, present ? items[index].name : "");
    }
}
void dvr_view_list_no_sd(bool show)
{
    visible("files.no_sd", show);
}
void dvr_view_set_version(const char *version)
{
    text("version", version != NULL && version[0] ? version : "--");
}

void dvr_view_tab_text(int mode)
{
    const char *front = hcn_get_translation(mode == 0 ? dvr_front_video : dvr_front_photo);
    const char *rear = hcn_get_translation(mode == 0 ? dvr_rear_video : dvr_rear_photo);
    text("idle.tab.0", front);
    text("idle.tab.1", rear);
    text("files.tab.0", front);
    text("files.tab.1", rear);
}
void dvr_view_apply_language(void)
{
    ui_layout_page_refresh_text_all();
}

void dvr_view_popup(dvr_pop_e source, const char *title)
{
    text("popup.title", title);
    visible("popup.cancel", source != DVR_POP_NO_SD);
    visible("popup.loading", false);
}

void dvr_view_show_preview_hint(const char *hint)
{
    text("preview.hint", hint);
    visible("preview.hint", hint != NULL && hint[0] != '\0');
    if (s_preview_image != NULL)
        lv_obj_add_flag(s_preview_image, LV_OBJ_FLAG_HIDDEN);
}

void dvr_view_draw_preview(const uint8_t *rgba, uint32_t width, uint32_t height)
{
    lv_obj_t *area = widget("preview");
    if (rgba == NULL || area == NULL)
        return;
    if (s_pixels == NULL || s_pixels->header.w != width || s_pixels->header.h != height) {
        lv_draw_buf_t *pixels =
            lv_draw_buf_create(width, height, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
        if (pixels == NULL)
            return;
        if (s_preview_image == NULL) {
            s_preview_image = lv_canvas_create(area);
            lv_obj_remove_flag(s_preview_image, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_add_flag(s_preview_image, LV_OBJ_FLAG_EVENT_BUBBLE);
        }
        lv_canvas_set_draw_buf(s_preview_image, pixels);
        if (s_pixels != NULL)
            lv_draw_buf_destroy(s_pixels);
        s_pixels = pixels;
        lv_obj_center(s_preview_image);
    }
    for (uint32_t row = 0; row < height; ++row) {
        uint8_t *dest = s_pixels->data + row * s_pixels->header.stride;
        const uint8_t *source = rgba + row * width * 4;
        for (uint32_t column = 0; column < width; ++column) {
            dest[4 * column] = source[4 * column + 2];
            dest[4 * column + 1] = source[4 * column + 1];
            dest[4 * column + 2] = source[4 * column];
            dest[4 * column + 3] = source[4 * column + 3];
        }
    }
    lv_draw_buf_flush_cache(s_pixels, NULL);
    lv_canvas_set_draw_buf(s_preview_image, s_pixels);
    visible("preview.hint", false);
    lv_obj_remove_flag(s_preview_image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(s_preview_image);
}

static void dock_event(lv_event_t *event)
{
    lv_obj_t *icon = lv_event_get_user_data(event);
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED)
        lv_obj_add_state(icon, LV_STATE_PRESSED);
    else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST)
        lv_obj_remove_state(icon, LV_STATE_PRESSED);
}

static void scroll_event(lv_event_t *event)
{
    lv_obj_t *scroll = lv_event_get_target(event);
    int offset;
    if (s_stopping || s_repositioning || s_row_height <= 0 || s_list_count <= 0)
        return;
    offset = lv_obj_get_scroll_y(scroll) / s_row_height;
    if (offset < 0)
        offset = 0;
    if (offset != s_list_offset)
        dvr_logic_list_offset(offset);
}

static void dvr_action(void *user, const char *page_name, const char *action, lv_event_code_t event,
                       lv_obj_t *object)
{
    const dvr_action_t *command = user;
    (void)page_name;
    (void)action;
    (void)event;
    (void)object;
    if (s_stopping)
        return;
    if (command->index < 0) {
        if (!dvr_logic_back())
            displayfocusmanager_go_home();
    } else
        dvr_logic_click(command->click, command->index);
}

void ui_layout_dvr_stop(void)
{
    if (s_stopping)
        return;
    s_stopping = true;
    if (s_pixels != NULL && s_preview_image != NULL && lv_obj_is_valid(s_preview_image)) {
        lv_canvas_set_draw_buf(s_preview_image, s_pixels);
    }
    if (s_running) {
        on_dvr_page_destory();
        s_running = false;
    }
    for (size_t index = 0; index < sizeof(s_actions) / sizeof(s_actions[0]); ++index)
        ui_layout_page_action_unregister("dvr", s_actions[index].name);
}

static void dvr_close(void);
static void root_deleted(lv_event_t *event)
{
    ui_layout_dvr_stop();
    lv_obj_clean(lv_event_get_target(event));
    s_preview_image = NULL;
    dvr_close();
}

static void dvr_close(void)
{
    ui_layout_dvr_stop();
    if (s_page.root != NULL && lv_obj_is_valid(s_page.root))
        lv_obj_remove_event_cb(s_page.root, root_deleted);
    ui_layout_page_close(&s_page);
    s_preview_image = NULL;
    if (s_pixels != NULL) {
        lv_draw_buf_destroy(s_pixels);
        s_pixels = NULL;
    }
    s_list_count = 0;
    s_list_offset = 0;
}

static lv_obj_t *dvr_open(void)
{
    if (s_page.root != NULL)
        return s_stopping ? NULL : s_page.root;
    s_stopping = false;
    for (size_t index = 0; index < sizeof(s_actions) / sizeof(s_actions[0]); ++index) {
        if (ui_layout_page_action_register("dvr", s_actions[index].name, dvr_action,
                                           (void *)&s_actions[index]) != 0) {
            dvr_close();
            return NULL;
        }
    }
    if (ui_layout_page_create(&s_page, "dvr") == NULL) {
        dvr_close();
        return NULL;
    }
    const ui_layout_node_t *first = ui_layout_page_bind_node("dvr", "dvr.row.0");
    const ui_layout_node_t *second = ui_layout_page_bind_node("dvr", "dvr.row.1");
    lv_obj_t *scroll = widget("files.scroll");
    if (first == NULL || second == NULL || scroll == NULL || widget("preview") == NULL) {
        dvr_close();
        return NULL;
    }
    s_row_height = (int)second->y - (int)first->y;
    if (s_row_height <= 0) {
        dvr_close();
        return NULL;
    }
    for (int index = 0; index < 4; ++index) {
        char member[64];
        snprintf(member, sizeof(member), "dock.%d", index);
        lv_obj_t *button = widget(member);
        snprintf(member, sizeof(member), "dock.icon.%d", index);
        lv_obj_t *icon = widget(member);
        if (button != NULL && icon != NULL)
            lv_obj_add_event_cb(button, dock_event, LV_EVENT_ALL, icon);
    }
    lv_obj_add_event_cb(scroll, scroll_event, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(s_page.root, root_deleted, LV_EVENT_DELETE, NULL);
    s_running = true;
    dvr_page_init();
    return s_page.root;
}

const ui_layout_page_module_t ui_layout_dvr_module = {"dvr", dvr_open, dvr_close};
