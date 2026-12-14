#include "ui_layout_radio.h"
#include "ui_layout_page.h"
#include "mvvm/viewmodel/radio_viewmodel.h"
#include "displayfocusmanager.h"
#include "hcn_theme.h"
#include "hcn_ui.h"
#include "definition.h"
#include "pager.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#define RADIO_SLOTS RADIO_MODEL_PRESETS

static ui_layout_page_t s_page;
static radio_viewmodel_t s_vm;
static int s_theme_subscription;
static lv_obj_t *s_slider;
static int s_presets[RADIO_SLOTS];
static int s_highlight = -2;
static bool s_stopping;
static bool s_dragging;
static int s_last_theme = -1;

static const char *s_commands[] = {"back", "as", "seek_down", "mute", "seek_up", "favorite"};

static void radio_close(void);
static void refresh(void);

bool ui_layout_radio_active(void)
{
    return s_page.root != NULL && !s_stopping;
}

lv_obj_t *ui_layout_radio_widget(const char *member, ui_layout_type_t type)
{
    char bind[64];
    const ui_layout_node_t *node;
    snprintf(bind, sizeof(bind), "radio.%s", member);
    node = ui_layout_bind_node(s_page.layout, bind);
    if (node == NULL)
        return NULL;
    if (type == UI_LAYOUT_TYPE_LABEL && node->type == UI_LAYOUT_TYPE_BUTTON)
        return ui_layout_bind_button_label(s_page.layout, bind);
    return node->type == type ? ui_layout_bind_widget(s_page.layout, bind) : NULL;
}

static void text(const char *member, const char *value)
{
    lv_obj_t *label = ui_layout_radio_widget(member, UI_LAYOUT_TYPE_LABEL);
    if (label != NULL && strcmp(lv_label_get_text(label), value) != 0)
        lv_label_set_text(label, value);
}

static void visible(lv_obj_t *obj, bool show)
{
    if (obj == NULL)
        return;
    if (show)
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *preset(int index, bool label)
{
    char member[32];
    snprintf(member, sizeof(member), label ? "preset.value.%d" : "preset.%d", index);
    return ui_layout_radio_widget(member, label ? UI_LAYOUT_TYPE_LABEL : UI_LAYOUT_TYPE_BUTTON);
}

void ui_layout_radio_presets(const int *freqs, int count)
{
    int index;
    for (index = 0; index < RADIO_SLOTS; ++index) {
        char value[48];
        int freq = freqs != NULL && index < count ? freqs[index] : 0;
        lv_obj_t *label = preset(index, true);
        s_presets[index] = freq;
        radio_viewmodel_format_frequency(freq, value, sizeof(value));
        if (label != NULL && strcmp(lv_label_get_text(label), value) != 0)
            lv_label_set_text(label, value);
    }
}

void ui_layout_radio_highlight(int index)
{
    int item;
    int theme = hcn_theme_current();
    bool changed = index != s_highlight;
    if (!changed && theme == s_last_theme)
        return;
    for (item = 0; item < RADIO_SLOTS; ++item) {
        lv_obj_t *button = preset(item, false);
        if (button == NULL)
            continue;
        if (item == index)
            lv_obj_add_state(button, LV_STATE_FOCUSED);
        else
            lv_obj_remove_state(button, LV_STATE_FOCUSED);
        lv_obj_t *label = preset(item, true);
        lv_color_t color = lv_color_hex(item == index ? 0x23e8dc : 0x9ba3a3);
        if (label != NULL)
            lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
        char member[32];
        snprintf(member, sizeof(member), "preset.number.%d", item);
        label = ui_layout_radio_widget(member, UI_LAYOUT_TYPE_LABEL);
        if (label != NULL)
            lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
    }
    if (changed && index >= 0) {
        lv_obj_t *pages = ui_layout_radio_widget("presets", UI_LAYOUT_TYPE_PAGER);
        if (pages != NULL)
            pager_set_page(pages, (uint32_t)index / 6, true);
    }
    s_highlight = index;
    s_last_theme = theme;
}

static void show_frequency(int frequency)
{
    char value[32];
    lv_obj_t *needle = ui_layout_radio_widget("needle", UI_LAYOUT_TYPE_IMAGE);
    int low = s_vm.minimum, high = s_vm.maximum;
    int position = frequency < low ? low : frequency > high ? high : frequency;
    radio_viewmodel_format_frequency(frequency, value, sizeof(value));
    text("freq", value);
    text("unit", VS_RADIO_BAND_IS_FM(s_vm.band) ? "MHz" : "KHz");
    if (needle != NULL && high > low)
        lv_obj_set_x(needle, 21 + (position - low) * 618 / (high - low));
}

static void refresh(void)
{
    const vs_radio_info_t *info = &s_vm.model->info;
    int selected = s_vm.selected;
    char value[24];
    if (!ui_layout_radio_active())
        return;
    bool range_valid = s_vm.model->range_valid && s_vm.step > 0;
    lv_slider_set_range(s_slider, 0, range_valid ? (s_vm.maximum - s_vm.minimum) / s_vm.step : 1);
    if (range_valid)
        lv_obj_remove_state(s_slider, LV_STATE_DISABLED);
    else
        lv_obj_add_state(s_slider, LV_STATE_DISABLED);
    snprintf(value, sizeof(value), "%s%d", VS_RADIO_BAND_IS_FM(s_vm.band) ? "FM" : "AM",
             VS_RADIO_BAND_INDEX(s_vm.band) + 1);
    text("band_lab", value);
    radio_viewmodel_format_frequency(s_vm.minimum, value, sizeof(value));
    text("minimum", value);
    radio_viewmodel_format_frequency(s_vm.maximum, value, sizeof(value));
    text("maximum", value);
    if (memcmp(s_vm.model->presets, s_presets, sizeof(s_presets)) != 0)
        ui_layout_radio_presets(s_vm.model->presets, s_vm.model->count);
    ui_layout_radio_highlight(selected);
    if (!s_dragging && range_valid) {
        lv_slider_set_value(s_slider, (info->freq - s_vm.minimum) / s_vm.step, LV_ANIM_OFF);
        show_frequency(info->freq);
    }
    lv_obj_t *favorite = ui_layout_radio_widget("favorite", UI_LAYOUT_TYPE_BUTTON);
    lv_obj_t *mute = ui_layout_radio_widget("mute", UI_LAYOUT_TYPE_BUTTON);
    lv_obj_t *unmute = ui_layout_radio_widget("unmute", UI_LAYOUT_TYPE_BUTTON);
    if (favorite != NULL) {
        if (selected >= 0)
            lv_obj_add_state(favorite, LV_STATE_FOCUSED);
        else
            lv_obj_remove_state(favorite, LV_STATE_FOCUSED);
    }
    visible(mute, !info->mute);
    visible(unmute, info->mute);
    visible(ui_layout_radio_widget("needle", UI_LAYOUT_TYPE_IMAGE), true);
}

/* 拖动时只更新显示，松手/失去按压才交 VM 提交；后端事件不覆盖拖动预览。 */
static void tune_event(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    int frequency;
    if (!ui_layout_radio_active() || s_slider == NULL)
        return;
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_VALUE_CHANGED && code != LV_EVENT_RELEASED &&
        code != LV_EVENT_PRESS_LOST)
        return;
    frequency = radio_viewmodel_frequency(&s_vm, lv_slider_get_value(s_slider));
    if (code == LV_EVENT_PRESSED) {
        s_dragging = true;
        if (radio_viewmodel_begin_tune(&s_vm) != 0)
            s_dragging = false;
    }
    if (code == LV_EVENT_VALUE_CHANGED)
        show_frequency(frequency);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (s_dragging) {
            LV_LOG_USER("radio tuning freq=%d", frequency);
            (void)radio_viewmodel_tune(&s_vm, frequency);
        }
        s_dragging = false;
        refresh();
    }
}

static void radio_action(void *user, const char *page, const char *action, lv_event_code_t event,
                         lv_obj_t *widget)
{
    int command = (int)(lv_uintptr_t)user;
    (void)page;
    (void)action;
    (void)widget;
    if (!ui_layout_radio_active())
        return;
    if (command >= 24) {
        if (event == LV_EVENT_LONG_PRESSED &&
            radio_viewmodel_save(&s_vm, command - 24) != 0)
            LV_LOG_WARN("radio preset save failed: slot=%d", command - 23);
        return;
    }
    if ((command == 2 || command == 4) &&
        (event == LV_EVENT_LONG_PRESSED || event == LV_EVENT_LONG_PRESSED_REPEAT)) {
        (void)radio_viewmodel_step(&s_vm, command == 4);
        return;
    }
    if (event != LV_EVENT_SHORT_CLICKED)
        return;
    if (command >= 6) {
        (void)radio_viewmodel_select(&s_vm, command - 6);
        return;
    }
    switch (command) {
    case 0:
        displayfocusmanager_go_home();
        break;
    case 1:
        (void)radio_viewmodel_scan(&s_vm, VS_RADIO_SCAN_AS);
        break;
    case 2:
        (void)radio_viewmodel_scan(&s_vm, VS_RADIO_SCAN_DOWN);
        break;
    case 3:
        (void)radio_viewmodel_toggle_mute(&s_vm);
        break;
    case 4:
        (void)radio_viewmodel_scan(&s_vm, VS_RADIO_SCAN_UP);
        break;
    case 5:
        if (radio_viewmodel_favorite(&s_vm) != 0)
            LV_LOG_WARN("radio favorite save failed");
        break;
    default:
        break;
    }
}

static void action_name(int index, char *name, size_t size)
{
    if (index < 6)
        snprintf(name, size, "%s", s_commands[index]);
    else if (index < 24)
        snprintf(name, size, "preset_%d", index - 6);
    else
        snprintf(name, size, "save_%d", index - 24);
}

static void unregister_actions(void)
{
    for (int index = 0; index < 42; ++index) {
        char name[32];
        action_name(index, name, sizeof(name));
        ui_layout_page_action_unregister("radio", name);
    }
}

/** VM 在消费线程完成业务派生后通知，View 只应用绑定。 */
static void radio_changed(void *context)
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

void ui_layout_radio_stop(void)
{
    s_stopping = s_page.root != NULL;
    radio_viewmodel_stop(&s_vm);
    hcn_theme_unsubscribe(s_theme_subscription);
    s_theme_subscription = 0;
    unregister_actions();
}

static void root_deleted(lv_event_t *event)
{
    ui_layout_radio_stop();
    lv_obj_clean(lv_event_get_target(event));
    radio_close();
}

static lv_obj_t *radio_open(void)
{
    lv_obj_t *area;
    if (s_page.root != NULL)
        return s_stopping ? NULL : s_page.root;
    for (int index = 0; index < 42; ++index) {
        char name[32];
        action_name(index, name, sizeof(name));
        if (ui_layout_page_action_register("radio", name, radio_action,
                                           (void *)(lv_uintptr_t)index) != 0) {
            unregister_actions();
            return NULL;
        }
    }
    if (ui_layout_page_create(&s_page, "radio") == NULL) {
        unregister_actions();
        return NULL;
    }
    area = ui_layout_radio_widget("tuner", UI_LAYOUT_TYPE_CONTAINER);
    if (area == NULL) {
        radio_close();
        return NULL;
    }
    s_slider = lv_slider_create(area);
    lv_obj_remove_style_all(s_slider);
    lv_obj_set_pos(s_slider, 24, 0);
    lv_obj_set_size(s_slider, 618, 110);
    lv_obj_set_ext_click_area(s_slider, 24);
    lv_obj_set_clickable(s_slider, true);
    lv_obj_remove_flag(s_slider, LV_OBJ_FLAG_ADV_HITTEST);
    lv_obj_set_style_bg_opa(s_slider, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_slider, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_slider, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_add_event_cb(s_slider, tune_event, LV_EVENT_ALL, NULL);
    radio_viewmodel_init(&s_vm);
    if (radio_viewmodel_start(&s_vm, radio_changed, NULL) != 0) {
        radio_close();
        return NULL;
    }
    memset(s_presets, 0, sizeof(s_presets));
    s_highlight = -2;
    s_last_theme = -1;
    s_dragging = false;
    lv_obj_add_event_cb(s_page.root, root_deleted, LV_EVENT_DELETE, NULL);
    if ((s_theme_subscription = hcn_theme_subscribe(theme_changed, NULL)) <= 0) {
        radio_close();
        return NULL;
    }
    refresh();
    return s_page.root;
}

static void radio_close(void)
{
    ui_layout_radio_stop();
    if (s_page.root != NULL && lv_obj_is_valid(s_page.root))
        lv_obj_remove_event_cb(s_page.root, root_deleted);
    ui_layout_page_close(&s_page);
    s_slider = NULL;
    s_stopping = false;
    s_dragging = false;
}

const ui_layout_page_module_t ui_layout_radio_module = {"radio", radio_open, radio_close};
