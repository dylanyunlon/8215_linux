#include "ui_layout_internal.h"
#include "pager.h"
#include "src/core/lv_obj_event_private.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

static ui_layout_root_parent_provider_t s_root_parent_provider;
static void *s_root_parent_user;

void ui_layout_set_root_parent_provider(ui_layout_root_parent_provider_t provider, void *user)
{
    s_root_parent_provider = provider;
    s_root_parent_user = user;
}

typedef struct {
    ui_layout_t *layout;
    uint16_t index;
#if LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR < 6
    lv_timer_t *timer;
    lv_state_t last_state;
#endif
} layout_button_state_ctx_t;

#define UI_LAYOUT_VISUAL_STYLE_PROPS                                                               \
    (UI_LAYOUT_PROP_BG_COLOR | UI_LAYOUT_PROP_TEXT_COLOR | UI_LAYOUT_PROP_BORDER_COLOR |           \
     UI_LAYOUT_PROP_INDICATOR_COLOR | UI_LAYOUT_PROP_RADIUS | UI_LAYOUT_PROP_BORDER_WIDTH |        \
     UI_LAYOUT_PROP_BORDER_OPA | UI_LAYOUT_PROP_BORDER_SIDE | UI_LAYOUT_PROP_BG_OPA |              \
     UI_LAYOUT_PROP_TEXT_OPA | UI_LAYOUT_PROP_TEXT_ALIGN | UI_LAYOUT_PROP_TEXT_VERTICAL_ALIGN |    \
     UI_LAYOUT_PROP_PAD_LEFT | UI_LAYOUT_PROP_PAD_TOP | UI_LAYOUT_PROP_PAD_RIGHT |                 \
     UI_LAYOUT_PROP_PAD_BOTTOM)

static void layout_list_item_apply_text_color(ui_layout_t *layout, uint16_t index, bool selected);

static const ui_layout_event_desc_t s_layout_events[] = {
    {"clicked", UI_LAYOUT_EVENT_CLICKED, LV_EVENT_CLICKED, true},
    {"pressed", UI_LAYOUT_EVENT_PRESSED, LV_EVENT_PRESSED, true},
    {"released", UI_LAYOUT_EVENT_RELEASED, LV_EVENT_RELEASED, true},
    {"short_clicked", UI_LAYOUT_EVENT_SHORT_CLICKED, LV_EVENT_SHORT_CLICKED, true},
    {"long_pressed", UI_LAYOUT_EVENT_LONG_PRESSED, LV_EVENT_LONG_PRESSED, true},
    {"long_pressed_repeat", UI_LAYOUT_EVENT_LONG_PRESSED_REPEAT, LV_EVENT_LONG_PRESSED_REPEAT,
     true},
    {"press_lost", UI_LAYOUT_EVENT_PRESS_LOST, LV_EVENT_PRESS_LOST, true},
    {"value_changed", UI_LAYOUT_EVENT_VALUE_CHANGED, LV_EVENT_VALUE_CHANGED, false},
    {"focused", UI_LAYOUT_EVENT_FOCUSED, LV_EVENT_FOCUSED, false},
    {"defocused", UI_LAYOUT_EVENT_DEFOCUSED, LV_EVENT_DEFOCUSED, false},
    {"ready", UI_LAYOUT_EVENT_READY, LV_EVENT_READY, false},
    {"cancel", UI_LAYOUT_EVENT_CANCEL, LV_EVENT_CANCEL, false},
    {"scroll_begin", UI_LAYOUT_EVENT_SCROLL_BEGIN, LV_EVENT_SCROLL_BEGIN, false},
    {"scroll_end", UI_LAYOUT_EVENT_SCROLL_END, LV_EVENT_SCROLL_END, false},
    {"scroll", UI_LAYOUT_EVENT_SCROLL, LV_EVENT_SCROLL, false},
    {"double_clicked", UI_LAYOUT_EVENT_DOUBLE_CLICKED, LV_EVENT_DOUBLE_CLICKED, true}};

const ui_layout_event_desc_t *ui_layout_event_table(size_t *count)
{
    if (count != NULL) {
        *count = sizeof(s_layout_events) / sizeof(s_layout_events[0]);
    }
    return s_layout_events;
}

uint16_t ui_layout_event_mask_from_name(const char *name)
{
    size_t i;

    if (name == NULL) {
        return 0u;
    }
    for (i = 0u; i < sizeof(s_layout_events) / sizeof(s_layout_events[0]); i++) {
        if (strcmp(s_layout_events[i].name, name) == 0) {
            return s_layout_events[i].mask;
        }
    }
    return 0u;
}

uint16_t ui_layout_event_mask_from_code(lv_event_code_t code)
{
    size_t i;

    for (i = 0u; i < sizeof(s_layout_events) / sizeof(s_layout_events[0]); i++) {
        if (s_layout_events[i].code == code) {
            return s_layout_events[i].mask;
        }
    }
    return 0u;
}

bool ui_layout_event_action_add(ui_layout_t *layout, uint16_t node_index, uint16_t event_mask,
                                const char *action)
{
    ui_layout_event_action_t *binding;

    if (layout == NULL || node_index >= UI_LAYOUT_MAX_NODES || event_mask == 0u ||
        (event_mask & (uint16_t)(event_mask - 1u)) != 0u || action == NULL || action[0] == '\0' ||
        layout->event_action_count >= UI_LAYOUT_MAX_EVENT_ACTIONS) {
        return false;
    }
    binding = &layout->event_actions[layout->event_action_count++];
    binding->node_index = node_index;
    binding->event_mask = event_mask;
    binding->action = action;
    return true;
}

const ui_layout_event_action_t *
ui_layout_event_action_find(const ui_layout_t *layout, uint16_t node_index, uint16_t event_mask)
{
    uint16_t i;

    if (layout == NULL || event_mask == 0u) {
        return NULL;
    }
    for (i = 0u; i < layout->event_action_count; i++) {
        if (layout->event_actions[i].node_index == node_index &&
            (layout->event_actions[i].event_mask & event_mask) != 0u) {
            return &layout->event_actions[i];
        }
    }
    return NULL;
}

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

static void layout_copy_error(char *err, size_t err_cap, const char *message)
{
    if (err == NULL || err_cap == 0u) {
        return;
    }
    if (message == NULL) {
        message = "layout error";
    }
    (void)snprintf(err, err_cap, "%s", message);
}

void ui_layout_set_error(ui_layout_t *layout, const char *fmt, ...)
{
    va_list ap;

    if (layout == NULL || layout->error[0] != '\0') {
        return;
    }
    va_start(ap, fmt);
    (void)vsnprintf(layout->error, sizeof(layout->error), fmt, ap);
    va_end(ap);
}

ui_layout_t *ui_layout_new(void)
{
    ui_layout_t *layout;

    layout = (ui_layout_t *)calloc(1u, sizeof(*layout));
    if (layout == NULL) {
        return NULL;
    }
    layout->strings = (char *)malloc(UI_LAYOUT_MAX_STRING_POOL);
    if (layout->strings == NULL) {
        free(layout);
        return NULL;
    }
    layout->string_capacity = UI_LAYOUT_MAX_STRING_POOL;
    layout->string_used = 1u;
    layout->strings[0] = '\0';
    layout->root_index = 0xffffu;
    layout->active_theme = UI_LAYOUT_THEME_DAY;
    layout->stats.ram_retained_bytes = (uint32_t)sizeof(*layout) + layout->string_capacity;
    layout->stats.ram_peak_bytes = layout->stats.ram_retained_bytes;

    for (uint32_t i = 0u; i < UI_LAYOUT_MAX_NODES; i++) {
        layout->nodes[i].parent = 0xffffu;
        layout->nodes[i].long_mode = 0xffu;
        layout->nodes[i].scrollbar_mode = 0xffu;
        layout->nodes[i].bar_mode = 0xffu;
        layout->nodes[i].rows = 1;
        layout->nodes[i].columns = 1;
        layout->nodes[i].clickable = -1;
        layout->nodes[i].scrollable = -1;
    }
    return layout;
}

static void layout_button_state_contexts_free(ui_layout_t *layout)
{
    uint32_t i;

    for (i = 0u; i < UI_LAYOUT_MAX_NODES; i++) {
#if LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR < 6
        layout_button_state_ctx_t *ctx = layout->button_state_ctx[i];
        if (ctx != NULL && ctx->timer != NULL) {
            lv_timer_delete(ctx->timer);
        }
#endif
        free(layout->button_state_ctx[i]);
        layout->button_state_ctx[i] = NULL;
    }
}

void ui_layout_destroy(ui_layout_t *layout)
{
    if (layout == NULL) {
        return;
    }
    layout_button_state_contexts_free(layout);
    for (uint16_t index = 0; index < layout->node_count; index++)
        free(layout->image_sources[index]);
    free(layout->strings);
    free(layout);
}

const char *ui_layout_error(const ui_layout_t *layout)
{
    if (layout == NULL || layout->error[0] == '\0') {
        return "ok";
    }
    return layout->error;
}

const char *ui_layout_intern(ui_layout_t *layout, const char *text)
{
    size_t length;
    uint32_t offset;

    if (layout == NULL || text == NULL) {
        return NULL;
    }
    if (text[0] == '\0') {
        return layout->strings;
    }
    for (offset = 0u; offset < layout->string_used;
         offset += (uint32_t)strlen(layout->strings + offset) + 1u) {
        if (strcmp(layout->strings + offset, text) == 0) {
            return layout->strings + offset;
        }
    }
    length = strlen(text) + 1u;
    if (length > layout->string_capacity - layout->string_used) {
        ui_layout_set_error(layout, "string pool exhausted");
        return NULL;
    }
    memcpy(layout->strings + layout->string_used, text, length);
    offset = layout->string_used;
    layout->string_used += (uint32_t)length;
    return layout->strings + offset;
}

const char *ui_layout_string_at(const ui_layout_t *layout, uint32_t offset)
{
    size_t i;

    if (layout == NULL || offset >= layout->string_used) {
        return NULL;
    }
    for (i = (size_t)offset; i < layout->string_used; i++) {
        if (layout->strings[i] == '\0') {
            return layout->strings + offset;
        }
    }
    return NULL;
}

static bool layout_id_exists(const ui_layout_t *layout, uint16_t count, const char *id)
{
    for (uint16_t i = 0u; i < count; i++) {
        if (layout->nodes[i].id != NULL && strcmp(layout->nodes[i].id, id) == 0) {
            return true;
        }
    }
    return false;
}

static bool layout_bind_exists(const ui_layout_t *layout, uint16_t count, const char *bind_key)
{
    for (uint16_t i = 0u; i < count; i++) {
        if (layout->nodes[i].bind != NULL && strcmp(layout->nodes[i].bind, bind_key) == 0) {
            return true;
        }
    }
    return false;
}

bool ui_layout_validate_model(ui_layout_t *layout)
{
    uint16_t count;

    if (layout == NULL) {
        return false;
    }
    count = layout->node_count;
    if (count == 0u || count > UI_LAYOUT_MAX_NODES) {
        ui_layout_set_error(layout, "node count out of range: %u", (unsigned)count);
        return false;
    }
    if (layout->nodes[0].type != UI_LAYOUT_TYPE_SCREEN) {
        ui_layout_set_error(layout, "first node must be screen");
        return false;
    }
    for (uint16_t i = 0u; i < count; i++) {
        ui_layout_node_t *node = &layout->nodes[i];
        if (node->id == NULL || node->id[0] == '\0') {
            ui_layout_set_error(layout, "node %u has no id", (unsigned)i);
            return false;
        }
        if (node->type < UI_LAYOUT_TYPE_SCREEN || node->type > UI_LAYOUT_TYPE_SCROLL_VIEW) {
            ui_layout_set_error(layout, "node %u has invalid type %u", (unsigned)i,
                                (unsigned)node->type);
            return false;
        }
        if (layout_id_exists(layout, i, node->id)) {
            ui_layout_set_error(layout, "duplicate node id '%s'", node->id);
            return false;
        }
        if (node->bind != NULL && node->bind[0] != '\0' &&
            layout_bind_exists(layout, i, node->bind)) {
            ui_layout_set_error(layout, "duplicate node bind '%s'", node->bind);
            return false;
        }
        if (node->action != NULL && node->action[0] != '\0' &&
            strlen(node->action) >= UI_LAYOUT_ACTION_NAME_MAX) {
            ui_layout_set_error(layout, "node '%s' action name too long", node->id);
            return false;
        }
        if (i == 0u) {
            if (node->parent != 0xffffu) {
                ui_layout_set_error(layout, "root screen has a parent");
                return false;
            }
            node->depth = 0u;
        } else {
            if (node->type == UI_LAYOUT_TYPE_SCREEN) {
                ui_layout_set_error(layout, "multiple screen nodes");
                return false;
            }
            if (node->parent >= count || node->parent >= i) {
                ui_layout_set_error(layout, "node %u has invalid parent %u", (unsigned)i,
                                    (unsigned)node->parent);
                return false;
            }
            node->depth = (uint16_t)(layout->nodes[node->parent].depth + 1u);
            if (node->depth > UI_LAYOUT_MAX_DEPTH) {
                ui_layout_set_error(layout, "node %u exceeds max depth", (unsigned)i);
                return false;
            }
            if (node->type == UI_LAYOUT_TYPE_LIST_ITEM &&
                layout->nodes[node->parent].type != UI_LAYOUT_TYPE_LIST) {
                ui_layout_set_error(layout, "list_item '%s' must have a list parent", node->id);
                return false;
            }
            if (layout->nodes[node->parent].type == UI_LAYOUT_TYPE_LIST &&
                node->type != UI_LAYOUT_TYPE_LIST_ITEM) {
                ui_layout_set_error(layout, "list '%s' accepts only list_item children",
                                    layout->nodes[node->parent].id);
                return false;
            }
            if (layout->nodes[node->parent].type == UI_LAYOUT_TYPE_LIST_ITEM) {
                ui_layout_set_error(layout, "list_item '%s' cannot contain children",
                                    layout->nodes[node->parent].id);
                return false;
            }
        }

        if (node->container_mode > 3 || node->direction > 1 || node->rows < 1 ||
            node->rows > UI_LAYOUT_MAX_NODES || node->columns < 1 ||
            node->columns > UI_LAYOUT_MAX_NODES || node->row_gap > 32767u ||
            node->column_gap > 32767u ||
            (node->type != UI_LAYOUT_TYPE_CONTAINER && node->type != UI_LAYOUT_TYPE_SCROLL_VIEW &&
             (node->container_mode != 0 || node->rows != 1 || node->columns != 1 ||
              node->row_gap != 0 || node->column_gap != 0)) ||
            (node->type != UI_LAYOUT_TYPE_PAGER && node->type != UI_LAYOUT_TYPE_SCROLL_VIEW &&
             node->direction != 0)) {
            ui_layout_set_error(layout, "invalid arrangement on '%s'", node->id);
            return false;
        }
        if (i > 0) {
            const ui_layout_node_t *parent = &layout->nodes[node->parent];
            uint32_t geometry = UI_LAYOUT_PROP_X | UI_LAYOUT_PROP_Y;
            if (parent->type == UI_LAYOUT_TYPE_PAGER || parent->container_mode == 1)
                geometry |= UI_LAYOUT_PROP_W | UI_LAYOUT_PROP_H;
            if ((parent->type == UI_LAYOUT_TYPE_PAGER && node->type != UI_LAYOUT_TYPE_CONTAINER) ||
                ((parent->type == UI_LAYOUT_TYPE_PAGER || parent->container_mode != 0) &&
                 (node->props & geometry))) {
                ui_layout_set_error(layout, "invalid automatic geometry on '%s'", node->id);
                return false;
            }
        }
        if (node->container_mode == 1) {
            uint32_t visible = 0;
            for (uint16_t child = i + 1; child < count; child++) {
                if (layout->nodes[child].parent == i && !layout->nodes[child].hidden)
                    visible++;
            }
            if (visible > (uint32_t)node->rows * node->columns) {
                ui_layout_set_error(layout, "grid capacity exceeded on '%s'", node->id);
                return false;
            }
        }
        if (node->type == UI_LAYOUT_TYPE_BAR || node->type == UI_LAYOUT_TYPE_SLIDER) {
            if ((node->props & UI_LAYOUT_PROP_BAR_RANGE) == 0u ||
                (node->props & UI_LAYOUT_PROP_BAR_VALUE) == 0u) {
                ui_layout_set_error(layout, "bar '%s' requires range and value", node->id);
                return false;
            }
        }
        if ((node->control_props & ~0x7fu) != 0u ||
            (node->type != UI_LAYOUT_TYPE_SLIDER &&
             (node->control_props & ~(node->type == UI_LAYOUT_TYPE_BUTTON
                                          ? UI_LAYOUT_CONTROL_EXT_CLICK_AREA : 0u)) != 0u) ||
            ((node->control_props & UI_LAYOUT_CONTROL_KNOB_RADIUS) != 0u &&
             node->knob_radius < 0) ||
            ((node->control_props & UI_LAYOUT_CONTROL_EXT_CLICK_AREA) != 0u &&
             node->ext_click_area > 64u)) {
            ui_layout_set_error(layout, "invalid control properties on '%s'", node->id);
            return false;
        }
        if (node->type == UI_LAYOUT_TYPE_SLIDER &&
            (node->bar_min >= node->bar_max || node->bar_value < node->bar_min ||
             node->bar_value > node->bar_max || (node->bar_mode != 0xffu && node->bar_mode > 1))) {
            ui_layout_set_error(layout, "invalid slider range/value/mode on '%s'", node->id);
            return false;
        }
        if ((node->type == UI_LAYOUT_TYPE_SCREEN || node->type == UI_LAYOUT_TYPE_CONTAINER ||
             node->type == UI_LAYOUT_TYPE_SCROLL_VIEW || node->type == UI_LAYOUT_TYPE_PAGER) &&
            (node->props &
             (UI_LAYOUT_VISUAL_STYLE_PROPS &
              ~((node->type == UI_LAYOUT_TYPE_CONTAINER || node->type == UI_LAYOUT_TYPE_SCROLL_VIEW)
                    ? (UI_LAYOUT_PROP_PAD_LEFT | UI_LAYOUT_PROP_PAD_RIGHT | UI_LAYOUT_PROP_PAD_TOP |
                       UI_LAYOUT_PROP_PAD_BOTTOM)
                    : 0u))) != 0u) {
            ui_layout_set_error(
                layout, "style fields are not supported on screen/container node '%s'", node->id);
            return false;
        }
        if ((node->type == UI_LAYOUT_TYPE_SCREEN || node->type == UI_LAYOUT_TYPE_CONTAINER ||
             node->type == UI_LAYOUT_TYPE_SCROLL_VIEW || node->type == UI_LAYOUT_TYPE_PAGER) &&
            (node->props & UI_LAYOUT_PROP_CLICKABLE) != 0u) {
            ui_layout_set_error(layout, "clickable is not supported on screen/container node '%s'",
                                node->id);
            return false;
        }
        if ((node->props & UI_LAYOUT_PROP_SCROLLABLE) != 0u || node->scrollbar_mode != 0xffu) {
            if (node->type != UI_LAYOUT_TYPE_LIST && node->type != UI_LAYOUT_TYPE_SCROLL_VIEW) {
                ui_layout_set_error(
                    layout, "scroll fields are supported only on list/scroll_view '%s'", node->id);
                return false;
            }
        }
        if (node->type == UI_LAYOUT_TYPE_SCROLL_VIEW && node->scrollbar_mode != 0xffu &&
            node->scrollbar_mode > LV_SCROLLBAR_MODE_AUTO) {
            ui_layout_set_error(layout, "invalid scroll_view scrollbar mode '%s'", node->id);
            return false;
        }
        if (node->type == UI_LAYOUT_TYPE_SCROLL_VIEW && (node->props & UI_LAYOUT_PROP_SCROLLABLE)) {
            ui_layout_set_error(layout, "scroll_view is always scrollable '%s'", node->id);
            return false;
        }
        if ((node->props & (UI_LAYOUT_PROP_SELECTED_TEXT_COLOR | UI_LAYOUT_PROP_IDLE_TEXT_COLOR)) !=
                0u &&
            node->type != UI_LAYOUT_TYPE_LIST) {
            ui_layout_set_error(layout, "list text colors are supported only on list '%s'",
                                node->id);
            return false;
        }
        if (node->type != UI_LAYOUT_TYPE_LABEL && node->type != UI_LAYOUT_TYPE_BUTTON &&
            node->type != UI_LAYOUT_TYPE_LIST_ITEM &&
            (node->props & UI_LAYOUT_PROP_TEXT_VERTICAL_ALIGN) != 0u) {
            ui_layout_set_error(layout, "text_vertical_align on unsupported node '%s'", node->id);
            return false;
        }
        if ((node->props & UI_LAYOUT_PROP_TEXT_VERTICAL_ALIGN) != 0u &&
            node->text_vertical_align > UI_LAYOUT_TEXT_VERTICAL_BOTTOM) {
            ui_layout_set_error(layout, "invalid text_vertical_align on '%s'", node->id);
            return false;
        }
        if (node->type == UI_LAYOUT_TYPE_LABEL &&
            (node->props & (UI_LAYOUT_PROP_BG_COLOR | UI_LAYOUT_PROP_BG_OPA)) != 0u) {
            ui_layout_set_error(layout, "background fields are not supported on label node '%s'",
                                node->id);
            return false;
        }
        for (uint8_t s = 0u; s < UI_LAYOUT_BUTTON_STATE_COUNT; s++) {
            if (node->state_images[s] != NULL && node->state_images[s][0] == '\0') {
                ui_layout_set_error(layout, "empty button state image on '%s'", node->id);
                return false;
            }
            if (node->type != UI_LAYOUT_TYPE_BUTTON && node->state_images[s] != NULL) {
                ui_layout_set_error(layout, "state_images on non-button node '%s'", node->id);
                return false;
            }
        }
        if (node->type != UI_LAYOUT_TYPE_BUTTON &&
            (node->props & (UI_LAYOUT_PROP_BORDER_WIDTH | UI_LAYOUT_PROP_BORDER_COLOR |
                            UI_LAYOUT_PROP_BORDER_OPA | UI_LAYOUT_PROP_BORDER_SIDE)) != 0u) {
            ui_layout_set_error(layout, "border_* is not supported on non-button node '%s'",
                                node->id);
            return false;
        }
        for (uint8_t t = 0u; t < UI_LAYOUT_THEME_COUNT; t++) {
            const ui_layout_theme_override_t *ov = &node->themes[t];
            if ((node->type == UI_LAYOUT_TYPE_SCREEN || node->type == UI_LAYOUT_TYPE_CONTAINER ||
                 node->type == UI_LAYOUT_TYPE_SCROLL_VIEW || node->type == UI_LAYOUT_TYPE_PAGER) &&
                ov->props != 0u) {
                ui_layout_set_error(
                    layout, "theme overrides are not supported on screen/container node '%s'",
                    node->id);
                return false;
            }
            if (node->type == UI_LAYOUT_TYPE_LABEL &&
                (ov->props & (UI_LAYOUT_THEME_BG_COLOR | UI_LAYOUT_THEME_BG_OPA)) != 0u) {
                ui_layout_set_error(
                    layout, "theme background overrides are not supported on label node '%s'",
                    node->id);
                return false;
            }
            if ((ov->props & UI_LAYOUT_THEME_SRC) != 0u && node->type != UI_LAYOUT_TYPE_IMAGE &&
                node->type != UI_LAYOUT_TYPE_BUTTON && node->type != UI_LAYOUT_TYPE_LIST &&
                node->type != UI_LAYOUT_TYPE_LIST_ITEM) {
                ui_layout_set_error(layout, "theme src on unsupported node '%s'", node->id);
                return false;
            }
            if ((ov->props & UI_LAYOUT_THEME_SRC) != 0u &&
                (ov->src == NULL || ov->src[0] == '\0')) {
                ui_layout_set_error(layout, "theme src is empty on '%s'", node->id);
                return false;
            }
            if ((ov->props &
                 (UI_LAYOUT_THEME_SELECTED_TEXT_COLOR | UI_LAYOUT_THEME_IDLE_TEXT_COLOR)) != 0u &&
                node->type != UI_LAYOUT_TYPE_LIST) {
                ui_layout_set_error(layout, "list text colors are supported only on list '%s'",
                                    node->id);
                return false;
            }
            if ((ov->props & UI_LAYOUT_THEME_BORDER_COLOR) != 0u &&
                node->type != UI_LAYOUT_TYPE_BUTTON) {
                ui_layout_set_error(layout, "theme border_color on non-button node '%s'", node->id);
                return false;
            }
            if ((ov->props & UI_LAYOUT_THEME_STATE_IMAGES) != 0u) {
                bool any = false;

                if (node->type != UI_LAYOUT_TYPE_BUTTON) {
                    ui_layout_set_error(layout, "theme state_images on non-button node '%s'",
                                        node->id);
                    return false;
                }
                for (uint8_t s = 0u; s < UI_LAYOUT_BUTTON_STATE_COUNT; s++) {
                    if (ov->state_images[s] != NULL && ov->state_images[s][0] == '\0') {
                        ui_layout_set_error(layout, "empty theme button state image on '%s'",
                                            node->id);
                        return false;
                    }
                    if (ov->state_images[s] != NULL) {
                        any = true;
                    }
                }
                if (!any) {
                    ui_layout_set_error(layout, "theme state_images is empty on '%s'", node->id);
                    return false;
                }
            }
        }
    }

    for (uint16_t b = 0u; b < layout->event_action_count; b++) {
        const ui_layout_event_action_t *binding = &layout->event_actions[b];
        const ui_layout_node_t *node;

        if (binding->node_index >= count) {
            ui_layout_set_error(layout, "event action %u references invalid node %u", (unsigned)b,
                                (unsigned)binding->node_index);
            return false;
        }
        if (binding->event_mask == 0u ||
            (binding->event_mask & (uint16_t)(binding->event_mask - 1u)) != 0u) {
            ui_layout_set_error(layout, "event action %u has invalid event mask", (unsigned)b);
            return false;
        }
        if (binding->action == NULL || binding->action[0] == '\0' ||
            strlen(binding->action) >= UI_LAYOUT_ACTION_NAME_MAX) {
            ui_layout_set_error(layout, "event action %u has invalid action name", (unsigned)b);
            return false;
        }
        node = &layout->nodes[binding->node_index];
        if (node->action != NULL && node->action[0] != '\0') {
            ui_layout_set_error(layout, "node '%s' mixes action and events object", node->id);
            return false;
        }
        for (uint16_t other = 0u; other < b; other++) {
            if (layout->event_actions[other].node_index == binding->node_index &&
                layout->event_actions[other].event_mask == binding->event_mask) {
                ui_layout_set_error(layout, "node '%s' repeats an event mapping", node->id);
                return false;
            }
        }
    }

    layout->root_index = 0u;
    layout->stats.node_count = count;
    return true;
}

const ui_layout_node_t *ui_layout_node_at(const ui_layout_t *layout, uint32_t index)
{
    if (layout == NULL || index >= layout->node_count) {
        return NULL;
    }
    return &layout->nodes[index];
}

const ui_layout_node_t *ui_layout_find(const ui_layout_t *layout, const char *id)
{
    if (layout == NULL || id == NULL) {
        return NULL;
    }
    for (uint32_t i = 0u; i < layout->node_count; i++) {
        if (layout->nodes[i].id != NULL && strcmp(layout->nodes[i].id, id) == 0) {
            return &layout->nodes[i];
        }
    }
    return NULL;
}

const ui_layout_node_t *ui_layout_bind_node(const ui_layout_t *layout, const char *bind_key)
{
    if (layout == NULL || bind_key == NULL || bind_key[0] == 0) {
        return NULL;
    }
    for (uint32_t i = 0u; i < layout->node_count; i++) {
        if (layout->nodes[i].bind != NULL && strcmp(layout->nodes[i].bind, bind_key) == 0) {
            return &layout->nodes[i];
        }
    }
    return NULL;
}

lv_obj_t *ui_layout_bind_widget(const ui_layout_t *layout, const char *bind_key)
{
    if (layout == NULL || bind_key == NULL || bind_key[0] == 0) {
        return NULL;
    }
    for (uint32_t i = 0u; i < layout->node_count; i++) {
        if (layout->nodes[i].bind != NULL && strcmp(layout->nodes[i].bind, bind_key) == 0) {
            return layout->widgets[i];
        }
    }
    return NULL;
}

lv_obj_t *ui_layout_bind_button_label(const ui_layout_t *layout, const char *bind_key)
{
    const ui_layout_node_t *node = ui_layout_bind_node(layout, bind_key);
    if (node == NULL || node->type != UI_LAYOUT_TYPE_BUTTON)
        return NULL;
    return layout->button_labels[node - layout->nodes];
}

lv_obj_t *ui_layout_bind_list_item_label(const ui_layout_t *layout, const char *bind_key)
{
    if (layout == NULL || bind_key == NULL || bind_key[0] == 0) {
        return NULL;
    }
    for (uint32_t i = 0u; i < layout->node_count; i++) {
        if (layout->nodes[i].type == UI_LAYOUT_TYPE_LIST_ITEM && layout->nodes[i].bind != NULL &&
            strcmp(layout->nodes[i].bind, bind_key) == 0) {
            return layout->list_item_labels[i];
        }
    }
    return NULL;
}

bool ui_layout_list_item_set_selected(ui_layout_t *layout, const char *bind_key, bool selected)
{
    if (layout == NULL || bind_key == NULL || bind_key[0] == 0) {
        return false;
    }
    for (uint32_t i = 0u; i < layout->node_count; i++) {
        if (layout->nodes[i].type == UI_LAYOUT_TYPE_LIST_ITEM && layout->nodes[i].bind != NULL &&
            strcmp(layout->nodes[i].bind, bind_key) == 0) {
            lv_obj_t *arrow = layout->list_item_arrows[i];

            if (arrow != NULL && lv_obj_is_valid(arrow)) {
                lv_obj_set_style_opa(arrow, selected ? LV_OPA_COVER : LV_OPA_TRANSP,
                                     LV_PART_MAIN | LV_STATE_DEFAULT);
            }
            layout->list_item_selected[i] = selected ? 1u : 0u;
            layout_list_item_apply_text_color(layout, (uint16_t)i, selected);
            return true;
        }
    }
    return false;
}

void ui_layout_get_stats(const ui_layout_t *layout, ui_layout_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    if (layout == NULL) {
        memset(out, 0, sizeof(*out));
        return;
    }
    *out = layout->stats;
}

uint64_t ui_layout_now_us(void)
{
#if defined(_WIN32)
    static LARGE_INTEGER frequency;
    LARGE_INTEGER counter;

    if (frequency.QuadPart == 0) {
        QueryPerformanceFrequency(&frequency);
    }
    QueryPerformanceCounter(&counter);
    return (uint64_t)((counter.QuadPart * 1000000ULL) / (uint64_t)frequency.QuadPart);
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0u;
    }
    return ((uint64_t)ts.tv_sec * 1000000ULL) + ((uint64_t)ts.tv_nsec / 1000ULL);
#endif
}

uint32_t ui_layout_fnv1a32(const unsigned char *data, size_t size)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0u; i < size; i++) {
        hash ^= (uint32_t)data[i];
        hash *= 16777619u;
    }
    return hash;
}

int ui_layout_read_file(const char *path, unsigned char **out_data, uint32_t *out_size, char *err,
                        size_t err_cap)
{
    FILE *file;
    long size;
    unsigned char *data;
    size_t read_size;

    if (path == NULL || out_data == NULL || out_size == NULL) {
        layout_copy_error(err, err_cap, "invalid file arguments");
        return -1;
    }
    *out_data = NULL;
    *out_size = 0u;
    file = fopen(path, "rb");
    if (file == NULL) {
        if (err != NULL && err_cap > 0u) {
            (void)snprintf(err, err_cap, "cannot open layout file: %s", path);
        }
        return -1;
    }
    if (fseek(file, 0L, SEEK_END) != 0) {
        fclose(file);
        layout_copy_error(err, err_cap, "cannot seek layout file");
        return -1;
    }
    size = ftell(file);
    if (size <= 0L || (unsigned long)size > UI_LAYOUT_FILE_MAX) {
        fclose(file);
        layout_copy_error(err, err_cap, "layout file size out of range");
        return -1;
    }
    if (fseek(file, 0L, SEEK_SET) != 0) {
        fclose(file);
        layout_copy_error(err, err_cap, "cannot rewind layout file");
        return -1;
    }
    data = (unsigned char *)malloc((size_t)size + 1u);
    if (data == NULL) {
        fclose(file);
        layout_copy_error(err, err_cap, "out of memory reading layout file");
        return -1;
    }
    read_size = fread(data, 1u, (size_t)size, file);
    fclose(file);
    if (read_size != (size_t)size) {
        free(data);
        layout_copy_error(err, err_cap, "short read from layout file");
        return -1;
    }
    data[size] = 0u;
    *out_data = data;
    *out_size = (uint32_t)size;
    return 0;
}

static const char *layout_resolve_text(ui_layout_t *layout, const ui_layout_node_t *node)
{
    const char *text;

    if (node->text == NULL) {
        return NULL;
    }
    if (node->text[0] != '@') {
        return node->text;
    }
    if (layout->resolver.resolve_text == NULL) {
        ui_layout_set_error(layout, "no text resolver for '%s'", node->text);
        return NULL;
    }
    text = layout->resolver.resolve_text(layout->resolver.user, node->text);
    if (text == NULL) {
        ui_layout_set_error(layout, "unresolved text token '%s'", node->text);
        return NULL;
    }
    return text;
}

static const lv_font_t *layout_resolve_font(ui_layout_t *layout, const ui_layout_node_t *node)
{
    const lv_font_t *font;

    if (node->font == NULL) {
        return NULL;
    }
    if (layout->resolver.resolve_font == NULL) {
        ui_layout_set_error(layout, "no font resolver for '%s'", node->font);
        return NULL;
    }
    font = layout->resolver.resolve_font(layout->resolver.user, node->font);
    if (font == NULL) {
        ui_layout_set_error(layout, "unresolved font token '%s'", node->font);
        return NULL;
    }
    return font;
}

static const char *layout_resolve_image_token(ui_layout_t *layout, const char *token, char *buf,
                                              size_t cap)
{
    const char *src;

    if (token == NULL) {
        return NULL;
    }
    if (token[0] != '@') {
        return token;
    }
    if (layout->resolver.resolve_image == NULL) {
        ui_layout_set_error(layout, "no image resolver for '%s'", token);
        return NULL;
    }
    src = layout->resolver.resolve_image(layout->resolver.user, token, buf, cap);
    if (src == NULL) {
        ui_layout_set_error(layout, "unresolved image token '%s'", token);
        return NULL;
    }
    return src;
}

static void layout_button_update_image(ui_layout_t *layout, uint16_t index, lv_obj_t *button);

int ui_layout_set_image_data(ui_layout_t *layout, const char *bind_key, const void *image)
{
    const ui_layout_node_t *node = ui_layout_bind_node(layout, bind_key);
    if (node == NULL || node->type != UI_LAYOUT_TYPE_IMAGE)
        return -1;
    uint16_t index = (uint16_t)(node - layout->nodes);
    lv_obj_t *widget = layout->widgets[index];
    if (widget == NULL || !lv_obj_is_valid(widget))
        return -1;
    layout->image_data[index] = image;
    if (image != NULL)
        lv_image_set_src(widget, image);
    else {
        const ui_layout_theme_override_t *active = &node->themes[layout->active_theme];
        const char *token = (active->props & UI_LAYOUT_THEME_SRC) != 0u ? active->src : node->src;
        char buffer[512];
        const char *resolved = layout_resolve_image_token(layout, token, buffer, sizeof(buffer));
        lv_image_set_src(widget, resolved);
    }
    return 0;
}

int ui_layout_set_image_sources(ui_layout_t *layout, const char *bind_key, const char *src,
                                const char *day_src)
{
    const ui_layout_node_t *found = ui_layout_bind_node(layout, bind_key);
    ui_layout_node_t *node;
    char *sources;
    char resolved[512];
    const char *image;
    size_t source_size;
    size_t day_size;
    uint16_t index;
    if (found == NULL ||
        (found->type != UI_LAYOUT_TYPE_IMAGE && found->type != UI_LAYOUT_TYPE_BUTTON) ||
        src == NULL || src[0] == '\0')
        return -1;
    if (day_src == NULL || day_src[0] == '\0')
        day_src = src;
    index = (uint16_t)(found - layout->nodes);
    if (layout->widgets[index] == NULL || !lv_obj_is_valid(layout->widgets[index]))
        return -1;
    /* 只跳过已成功设置的相同配置；主题切换和动态图片由各自入口刷新。 */
    if (layout->image_sources[index] != NULL && strcmp(found->src, src) == 0 &&
        strcmp(found->themes[UI_LAYOUT_THEME_DAY].src, day_src) == 0)
        return 0;
    source_size = strlen(src) + 1u;
    day_size = strlen(day_src) + 1u;
    if (source_size > SIZE_MAX - day_size)
        return -1;
    sources = malloc(source_size + day_size);
    if (sources == NULL)
        return -1;
    memcpy(sources, src, source_size);
    memcpy(sources + source_size, day_src, day_size);
    image = layout_resolve_image_token(
        layout, layout->active_theme == UI_LAYOUT_THEME_DAY ? sources + source_size : sources,
        resolved, sizeof(resolved));
    if (image == NULL) {
        free(sources);
        return -1;
    }
    node = &layout->nodes[index];
    node->src = sources;
    node->themes[UI_LAYOUT_THEME_NIGHT].src = sources;
    node->themes[UI_LAYOUT_THEME_NIGHT].props |= UI_LAYOUT_THEME_SRC;
    node->themes[UI_LAYOUT_THEME_DAY].src = sources + source_size;
    node->themes[UI_LAYOUT_THEME_DAY].props |= UI_LAYOUT_THEME_SRC;
    if (node->type == UI_LAYOUT_TYPE_BUTTON)
        layout_button_update_image(layout, index, layout->widgets[index]);
    else
        lv_image_set_src(layout->widgets[index],
                         layout->image_data[index] != NULL ? layout->image_data[index] : image);
    free(layout->image_sources[index]);
    layout->image_sources[index] = sources;
    return 0;
}

static const char *layout_resolve_image(ui_layout_t *layout, const ui_layout_node_t *node,
                                        char *buf, size_t cap)
{
    return layout_resolve_image_token(layout, node->src, buf, cap);
}

static bool layout_node_has_image_source(const ui_layout_node_t *node)
{
    uint8_t theme;

    if (node->src != NULL && node->src[0] != '\0') {
        return true;
    }
    for (theme = 0u; theme < UI_LAYOUT_THEME_COUNT; theme++) {
        if ((node->themes[theme].props & UI_LAYOUT_THEME_SRC) != 0u &&
            node->themes[theme].src != NULL && node->themes[theme].src[0] != '\0') {
            return true;
        }
    }
    return false;
}

static const ui_layout_node_t *layout_list_item_parent(const ui_layout_t *layout,
                                                       const ui_layout_node_t *node)
{
    const ui_layout_node_t *parent;

    if (node->parent == 0xffffu || node->parent >= layout->node_count) {
        return NULL;
    }
    parent = &layout->nodes[node->parent];
    return parent->type == UI_LAYOUT_TYPE_LIST ? parent : NULL;
}

static const ui_layout_node_t *layout_list_item_arrow_node(const ui_layout_t *layout,
                                                           uint16_t index)
{
    const ui_layout_node_t *node = &layout->nodes[index];
    const ui_layout_node_t *parent;

    if (layout_node_has_image_source(node)) {
        return node;
    }
    parent = layout_list_item_parent(layout, node);
    if (parent != NULL && layout_node_has_image_source(parent)) {
        return parent;
    }
    return node;
}

static const char *layout_list_item_arrow_token(ui_layout_t *layout, uint16_t index)
{
    const ui_layout_node_t *node = &layout->nodes[index];
    const ui_layout_node_t *parent;
    const ui_layout_theme_override_t *ov = &node->themes[layout->active_theme];

    if ((ov->props & UI_LAYOUT_THEME_SRC) != 0u && ov->src != NULL && ov->src[0] != '\0') {
        return ov->src;
    }
    if (node->src != NULL && node->src[0] != '\0') {
        return node->src;
    }
    parent = layout_list_item_parent(layout, node);
    if (parent != NULL) {
        ov = &parent->themes[layout->active_theme];
        if ((ov->props & UI_LAYOUT_THEME_SRC) != 0u && ov->src != NULL && ov->src[0] != '\0') {
            return ov->src;
        }
        if (parent->src != NULL && parent->src[0] != '\0') {
            return parent->src;
        }
    }
    return NULL;
}

static void layout_list_item_apply_text_color(ui_layout_t *layout, uint16_t index, bool selected)
{
    const ui_layout_node_t *node = &layout->nodes[index];
    const ui_layout_node_t *list = layout_list_item_parent(layout, node);
    const ui_layout_theme_override_t *ov;
    lv_obj_t *label = layout->list_item_labels[index];
    uint32_t color = 0u;
    bool has_color = false;

    if (list == NULL || label == NULL || !lv_obj_is_valid(label)) {
        return;
    }
    ov = &list->themes[layout->active_theme];
    if (selected) {
        if ((ov->props & UI_LAYOUT_THEME_SELECTED_TEXT_COLOR) != 0u) {
            color = ov->selected_text_color;
            has_color = true;
        } else if ((list->props & UI_LAYOUT_PROP_SELECTED_TEXT_COLOR) != 0u) {
            color = list->selected_text_color;
            has_color = true;
        }
    } else {
        if ((ov->props & UI_LAYOUT_THEME_IDLE_TEXT_COLOR) != 0u) {
            color = ov->idle_text_color;
            has_color = true;
        } else if ((list->props & UI_LAYOUT_PROP_IDLE_TEXT_COLOR) != 0u) {
            color = list->idle_text_color;
            has_color = true;
        }
    }
    if (has_color) {
        lv_obj_set_style_text_color(label, lv_color_hex(color), LV_PART_MAIN | LV_STATE_DEFAULT);
    }
}

static void layout_list_item_arrow_update_image(ui_layout_t *layout, uint16_t index,
                                                lv_obj_t *arrow)
{
    const char *token;
    const char *src;
    char src_buf[512];

    if (arrow == NULL || !lv_obj_is_valid(arrow)) {
        return;
    }
    token = layout_list_item_arrow_token(layout, index);
    if (token == NULL || token[0] == '\0') {
        lv_obj_add_flag(arrow, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    src = layout_resolve_image_token(layout, token, src_buf, sizeof(src_buf));
    if (src == NULL) {
        return;
    }
    lv_obj_remove_flag(arrow, LV_OBJ_FLAG_HIDDEN);
    lv_image_set_src(arrow, src);
}

static lv_obj_t *layout_button_background(ui_layout_t *layout, uint16_t index, lv_obj_t *button)
{
    lv_obj_t *image = layout->button_images[index];

    if (image != NULL && lv_obj_is_valid(image)) {
        return image;
    }
    image = lv_image_create(button);
    if (image == NULL) {
        return NULL;
    }
    lv_obj_remove_style_all(image);
    lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(image, LV_PCT(100), LV_PCT(100));
    lv_image_set_inner_align(image, LV_IMAGE_ALIGN_STRETCH);
    lv_obj_center(image);
    layout->button_images[index] = image;
    return image;
}

static ui_layout_button_state_t layout_button_visual_state(lv_obj_t *button)
{
    if (lv_obj_has_state(button, LV_STATE_DISABLED)) {
        return UI_LAYOUT_BUTTON_STATE_DISABLED;
    }
    if (lv_obj_has_state(button, LV_STATE_PRESSED)) {
        return UI_LAYOUT_BUTTON_STATE_PRESSED;
    }
    if (lv_obj_has_state(button, LV_STATE_FOCUSED)) {
        return UI_LAYOUT_BUTTON_STATE_FOCUSED;
    }
    return UI_LAYOUT_BUTTON_STATE_RELEASED;
}

static const char *layout_button_state_token(ui_layout_t *layout, const ui_layout_node_t *node,
                                             ui_layout_button_state_t state)
{
    const ui_layout_theme_override_t *ov = &node->themes[layout->active_theme];

    if (ov->state_images[state] != NULL) {
        return ov->state_images[state];
    }
    if (node->state_images[state] != NULL) {
        return node->state_images[state];
    }
    if (state != UI_LAYOUT_BUTTON_STATE_RELEASED) {
        if (ov->state_images[UI_LAYOUT_BUTTON_STATE_RELEASED] != NULL) {
            return ov->state_images[UI_LAYOUT_BUTTON_STATE_RELEASED];
        }
        if (node->state_images[UI_LAYOUT_BUTTON_STATE_RELEASED] != NULL) {
            return node->state_images[UI_LAYOUT_BUTTON_STATE_RELEASED];
        }
    }
    return NULL;
}

static const char *layout_button_base_token(ui_layout_t *layout, const ui_layout_node_t *node)
{
    const ui_layout_theme_override_t *ov = &node->themes[layout->active_theme];

    if ((ov->props & UI_LAYOUT_THEME_SRC) != 0u && ov->src != NULL) {
        return ov->src;
    }
    return node->src;
}

static void layout_button_update_image(ui_layout_t *layout, uint16_t index, lv_obj_t *button)
{
    ui_layout_node_t *node = &layout->nodes[index];
    const char *token = layout_button_state_token(layout, node, layout_button_visual_state(button));
    lv_obj_t *image = layout->button_images[index];
    char src_buf[512];
    const char *src;

    if (token == NULL) {
        token = layout_button_base_token(layout, node);
    }
    if (token == NULL) {
        if (image != NULL && lv_obj_is_valid(image)) {
            lv_obj_add_flag(image, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    src = layout_resolve_image_token(layout, token, src_buf, sizeof(src_buf));
    if (src == NULL) {
        return;
    }
    image = layout_button_background(layout, index, button);
    if (image == NULL) {
        return;
    }
    lv_obj_remove_flag(image, LV_OBJ_FLAG_HIDDEN);
    lv_image_set_src(image, src);
}

#if LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR < 6
static void layout_button_state_timer_cb(lv_timer_t *timer)
{
    layout_button_state_ctx_t *ctx = lv_timer_get_user_data(timer);
    lv_obj_t *button = ctx->layout->widgets[ctx->index];
    lv_state_t state;

    if (button == NULL || !lv_obj_is_valid(button)) {
        return;
    }
    state = lv_obj_get_state(button);
    if (state != ctx->last_state) {
        ctx->last_state = state;
        layout_button_update_image(ctx->layout, ctx->index, button);
    }
}
#else
static void layout_button_state_event_cb(lv_event_t *event)
{
    layout_button_state_ctx_t *ctx = (layout_button_state_ctx_t *)lv_event_get_user_data(event);
    lv_obj_t *button = lv_event_get_target(event);

    if (ctx == NULL || ctx->layout == NULL || button == NULL) {
        return;
    }
    layout_button_update_image(ctx->layout, ctx->index, button);
}

#endif

static void layout_button_watch_state(ui_layout_t *layout, uint16_t index, lv_obj_t *button)
{
    layout_button_state_ctx_t *ctx;
    bool has_state = false;

    for (uint8_t s = 0u; s < UI_LAYOUT_BUTTON_STATE_COUNT; s++) {
        if (layout->nodes[index].state_images[s] != NULL) {
            has_state = true;
            break;
        }
    }
    if (!has_state || layout->button_state_ctx[index] != NULL) {
        return;
    }
    ctx = (layout_button_state_ctx_t *)malloc(sizeof(*ctx));
    if (ctx == NULL) {
        return;
    }
    ctx->layout = layout;
    ctx->index = index;
    layout->button_state_ctx[index] = ctx;
#if LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR < 6
    ctx->last_state = lv_obj_get_state(button);
    ctx->timer = lv_timer_create(layout_button_state_timer_cb, 16u, ctx);
#else
    lv_obj_add_event_cb(button, layout_button_state_event_cb, LV_EVENT_STATE_CHANGED, ctx);
#endif
}

static int32_t layout_label_text_height(lv_obj_t *label, int32_t content_width)
{
    const char *text = lv_label_get_text(label);
    const lv_font_t *font;
    lv_point_t size = {0, 0};
    char *copy;
    size_t len;

    if (text == NULL) {
        return 0;
    }
    len = strlen(text);
    while (len > 0u && (text[len - 1u] == '\n' || text[len - 1u] == '\r')) {
        len--;
    }
    if (len == 0u) {
        return 0;
    }
    copy = (char *)malloc(len + 1u);
    if (copy == NULL) {
        return lv_obj_get_self_height(label);
    }
    memcpy(copy, text, len);
    copy[len] = '\0';
    font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
    lv_text_get_size(&size, copy, font, lv_obj_get_style_text_letter_space(label, LV_PART_MAIN),
                     lv_obj_get_style_text_line_space(label, LV_PART_MAIN), content_width,
                     LV_TEXT_FLAG_NONE);
    free(copy);
    return size.y;
}

static void layout_apply_label_vertical_align(lv_obj_t *label, const ui_layout_node_t *node)
{
    uint8_t align = (node->props & UI_LAYOUT_PROP_TEXT_VERTICAL_ALIGN) != 0u
                        ? node->text_vertical_align
                        : UI_LAYOUT_TEXT_VERTICAL_TOP;
    int32_t content_height;
    int32_t content_width;
    int32_t text_height;
    int32_t offset;
    int32_t pad_top;
    int32_t pad_bottom;
    int32_t pad_left;
    int32_t pad_right;
    int32_t border_width;

    if (align == UI_LAYOUT_TEXT_VERTICAL_TOP || (node->props & UI_LAYOUT_PROP_H) == 0u) {
        return;
    }
    pad_top = (node->props & UI_LAYOUT_PROP_PAD_TOP) != 0u ? node->pad_top : 0;
    lv_obj_set_style_pad_top(label, pad_top, LV_PART_MAIN | LV_STATE_DEFAULT);
    pad_bottom = lv_obj_get_style_pad_bottom(label, LV_PART_MAIN);
    pad_left = lv_obj_get_style_pad_left(label, LV_PART_MAIN);
    pad_right = lv_obj_get_style_pad_right(label, LV_PART_MAIN);
    border_width = lv_obj_get_style_border_width(label, LV_PART_MAIN);
    content_height = node->h - pad_top - pad_bottom - 2 * border_width;
    if ((node->props & UI_LAYOUT_PROP_W) != 0u) {
        content_width = node->w - pad_left - pad_right - 2 * border_width;
        if (content_width <= 0) {
            content_width = 1;
        }
    } else {
        content_width = LV_COORD_MAX;
    }
    text_height = layout_label_text_height(label, content_width);
    offset = content_height - text_height;
    if (offset <= 0) {
        return;
    }
    if (align == UI_LAYOUT_TEXT_VERTICAL_CENTER) {
        offset /= 2;
    }
    lv_obj_set_style_pad_top(label, pad_top + offset, LV_PART_MAIN | LV_STATE_DEFAULT);
}

int ui_layout_set_label_text(ui_layout_t *layout, const char *bind, const char *text)
{
    lv_obj_t *label = ui_layout_bind_widget(layout, bind);
    const ui_layout_node_t *node = ui_layout_bind_node(layout, bind);
    if (label == NULL || node == NULL || !lv_obj_check_type(label, &lv_label_class))
        return -1;
    lv_label_set_text(label, text != NULL ? text : "");
    layout_apply_label_vertical_align(label, node);
    return 0;
}

void ui_layout_refresh_text(ui_layout_t *layout)
{
    uint16_t index;

    if (layout == NULL)
        return;
    for (index = 0u; index < layout->node_count; index++) {
        const ui_layout_node_t *node = &layout->nodes[index];
        lv_obj_t *label = NULL;
        const char *text;

        if (node->text == NULL || strncmp(node->text, "@string/", 8u) != 0)
            continue;
        if (node->type == UI_LAYOUT_TYPE_LABEL)
            label = layout->widgets[index];
        else if (node->type == UI_LAYOUT_TYPE_BUTTON)
            label = layout->button_labels[index];
        else if (node->type == UI_LAYOUT_TYPE_LIST_ITEM)
            label = layout->list_item_labels[index];
        if (label == NULL)
            continue;
        text = layout_resolve_text(layout, node);
        if (text == NULL)
            continue;
        lv_label_set_text(label, text);
        if (node->type == UI_LAYOUT_TYPE_LABEL)
            layout_apply_label_vertical_align(label, node);
    }
}

static lv_align_t layout_button_text_align(const ui_layout_node_t *node)
{
    uint8_t align = (node->props & UI_LAYOUT_PROP_TEXT_VERTICAL_ALIGN) != 0u
                        ? node->text_vertical_align
                        : UI_LAYOUT_TEXT_VERTICAL_CENTER;

    if (align == UI_LAYOUT_TEXT_VERTICAL_TOP) {
        return LV_ALIGN_TOP_MID;
    }
    if (align == UI_LAYOUT_TEXT_VERTICAL_BOTTOM) {
        return LV_ALIGN_BOTTOM_MID;
    }
    return LV_ALIGN_CENTER;
}

static void layout_apply_common_style(ui_layout_t *layout, lv_obj_t *obj,
                                      const ui_layout_node_t *node)
{
    lv_style_selector_t main_sel = LV_PART_MAIN | LV_STATE_DEFAULT;
    lv_style_selector_t indicator_sel = LV_PART_INDICATOR | LV_STATE_DEFAULT;

    if (node->props & UI_LAYOUT_PROP_BG_COLOR) {
        lv_obj_set_style_bg_color(obj, lv_color_hex(node->bg_color), main_sel);
        if ((node->props & UI_LAYOUT_PROP_BG_OPA) == 0u) {
            lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, main_sel);
        }
    }
    if ((node->props & UI_LAYOUT_PROP_BG_OPA) &&
        (node->type != UI_LAYOUT_TYPE_BUTTON || (node->props & UI_LAYOUT_PROP_BG_COLOR) != 0u)) {
        lv_obj_set_style_bg_opa(obj, (lv_opa_t)node->bg_opa, main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_RADIUS) {
        lv_obj_set_style_radius(obj, node->radius, main_sel);
        /* Keep the filled track consistent with the configured outer corners. */
        if (node->type == UI_LAYOUT_TYPE_SLIDER || node->type == UI_LAYOUT_TYPE_BAR) {
            lv_obj_set_style_radius(obj, node->radius, indicator_sel);
        }
    }
    if (node->props & UI_LAYOUT_PROP_BORDER_WIDTH) {
        lv_obj_set_style_border_width(obj, node->border_width, main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_BORDER_COLOR) {
        lv_obj_set_style_border_color(obj, lv_color_hex(node->border_color), main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_BORDER_OPA) {
        lv_obj_set_style_border_opa(obj, (lv_opa_t)node->border_opa, main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_BORDER_SIDE) {
        lv_obj_set_style_border_side(obj, (lv_border_side_t)node->border_side, main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_PAD_LEFT) {
        lv_obj_set_style_pad_left(obj, node->pad_left, main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_PAD_TOP) {
        lv_obj_set_style_pad_top(obj, node->pad_top, main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_PAD_RIGHT) {
        lv_obj_set_style_pad_right(obj, node->pad_right, main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_PAD_BOTTOM) {
        lv_obj_set_style_pad_bottom(obj, node->pad_bottom, main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_TEXT_COLOR) {
        lv_obj_set_style_text_color(obj, lv_color_hex(node->text_color), main_sel);
    } else if (node->type == UI_LAYOUT_TYPE_BUTTON) {
        lv_obj_set_style_text_color(obj, lv_color_white(), main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_TEXT_OPA) {
        lv_obj_set_style_text_opa(obj, (lv_opa_t)node->text_opa, main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_TEXT_ALIGN) {
        lv_obj_set_style_text_align(obj, (lv_text_align_t)node->text_align, main_sel);
    }
    if (node->props & UI_LAYOUT_PROP_INDICATOR_COLOR) {
        lv_obj_set_style_bg_color(obj, lv_color_hex(node->indicator_color), indicator_sel);
    }

    (void)layout;
}

lv_obj_t *ui_layout_apply_node(ui_layout_t *layout, uint16_t index, lv_obj_t *root_parent)
{
    ui_layout_node_t *node;
    lv_obj_t *parent;
    lv_obj_t *obj;
    char src_buf[512];
    const char *src;
    const char *text;
    const lv_font_t *font;

    if (layout == NULL || index >= layout->node_count) {
        return NULL;
    }
    node = &layout->nodes[index];
    if (index == layout->root_index) {
        parent = root_parent;
        if (parent == NULL && s_root_parent_provider != NULL) {
            parent = s_root_parent_provider(s_root_parent_user);
        }
    } else {
        if (node->parent >= index) {
            ui_layout_set_error(layout, "parent not instantiated for '%s'", node->id);
            return NULL;
        }
        parent = layout->widgets[node->parent];
        if (parent == NULL) {
            ui_layout_set_error(layout, "missing parent widget for '%s'", node->id);
            return NULL;
        }
    }

    switch (node->type) {
    case UI_LAYOUT_TYPE_SCREEN:
    case UI_LAYOUT_TYPE_CONTAINER:
    case UI_LAYOUT_TYPE_SCROLL_VIEW:
        obj = lv_obj_create(parent);
        break;
    case UI_LAYOUT_TYPE_LABEL:
        obj = lv_label_create(parent);
        break;
    case UI_LAYOUT_TYPE_IMAGE:
        obj = lv_image_create(parent);
        break;
    case UI_LAYOUT_TYPE_BAR:
        obj = lv_bar_create(parent);
        break;
    case UI_LAYOUT_TYPE_SLIDER:
        obj = lv_slider_create(parent);
        break;
    case UI_LAYOUT_TYPE_BUTTON:
        obj = lv_button_create(parent);
        break;
    case UI_LAYOUT_TYPE_PAGER:
        obj = pager_create(parent);
        break;
    case UI_LAYOUT_TYPE_LIST:
        obj = lv_list_create(parent);
        break;
    case UI_LAYOUT_TYPE_LIST_ITEM:
        obj = lv_list_add_button(parent, NULL, NULL);
        break;
    default:
        ui_layout_set_error(layout, "unsupported node type for '%s'", node->id);
        return NULL;
    }
    if (obj == NULL) {
        ui_layout_set_error(layout, "cannot create widget for '%s'", node->id);
        return NULL;
    }

    layout->widgets[index] = obj;

    if ((node->props & UI_LAYOUT_PROP_RESET_STYLE) || node->type == UI_LAYOUT_TYPE_SCREEN ||
        node->type == UI_LAYOUT_TYPE_CONTAINER || node->type == UI_LAYOUT_TYPE_SCROLL_VIEW ||
        node->type == UI_LAYOUT_TYPE_BUTTON || node->type == UI_LAYOUT_TYPE_SLIDER) {
        lv_obj_remove_style_all(obj);
    }
    if (node->type == UI_LAYOUT_TYPE_LIST) {
        lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_COLUMN);
    } else if (node->type == UI_LAYOUT_TYPE_SCROLL_VIEW) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER |
                                    LV_OBJ_FLAG_SCROLL_ELASTIC);
        lv_obj_set_scroll_dir(obj, node->direction ? LV_DIR_VER : LV_DIR_HOR);
        lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
    } else if (node->type != UI_LAYOUT_TYPE_PAGER) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    }

    if (node->type == UI_LAYOUT_TYPE_LABEL) {
        text = layout_resolve_text(layout, node);
        if (text != NULL) {
            lv_label_set_text(obj, text);
        }
        if (node->long_mode != 0xffu) {
            lv_label_set_long_mode(obj, (lv_label_long_mode_t)node->long_mode);
        }
    } else if (node->type == UI_LAYOUT_TYPE_IMAGE) {
        src = layout_resolve_image(layout, node, src_buf, sizeof(src_buf));
        if (src != NULL) {
            lv_image_set_src(obj, src);
        }
        if (node->props & UI_LAYOUT_PROP_PIVOT) {
            lv_image_set_pivot(obj, node->pivot_x, node->pivot_y);
        }
        if (node->props & UI_LAYOUT_PROP_OFFSET_X) {
            lv_image_set_offset_x(obj, node->offset_x);
        }
        if (node->props & UI_LAYOUT_PROP_OFFSET_Y) {
            lv_image_set_offset_y(obj, node->offset_y);
        }
        if (node->props & UI_LAYOUT_PROP_ROTATION) {
            lv_image_set_rotation(obj, node->rotation);
        }
    } else if (node->type == UI_LAYOUT_TYPE_SLIDER) {
        lv_slider_set_mode(obj, node->bar_mode == 1 ? LV_SLIDER_MODE_SYMMETRICAL
                                                    : LV_SLIDER_MODE_NORMAL);
        lv_slider_set_range(obj, node->bar_min, node->bar_max);
        lv_slider_set_value(obj, node->bar_value, LV_ANIM_OFF);
        lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(obj, lv_color_hex(0x303030), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(obj, lv_color_hex(0x21d4c8), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_KNOB);
        lv_obj_set_style_bg_color(obj, lv_color_white(), LV_PART_KNOB);
        lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    } else if (node->type == UI_LAYOUT_TYPE_BAR) {
        if (node->bar_mode != 0xffu) {
            lv_bar_set_mode(obj, (lv_bar_mode_t)node->bar_mode);
        }
        if (node->props & UI_LAYOUT_PROP_BAR_RANGE) {
            lv_bar_set_range(obj, node->bar_min, node->bar_max);
        }
        if (node->props & UI_LAYOUT_PROP_BAR_VALUE) {
            lv_bar_set_value(obj, node->bar_value, LV_ANIM_OFF);
        }
    }

    if (node->type == UI_LAYOUT_TYPE_LABEL && node->font != NULL) {
        font = layout_resolve_font(layout, node);
        if (font != NULL) {
            lv_obj_set_style_text_font(obj, font, LV_PART_MAIN | LV_STATE_DEFAULT);
        }
    }

    if (node->type != UI_LAYOUT_TYPE_LIST_ITEM &&
        (node->props & (UI_LAYOUT_PROP_X | UI_LAYOUT_PROP_Y))) {
        lv_obj_set_pos(obj, node->x, node->y);
    }
    if (node->props & (UI_LAYOUT_PROP_W | UI_LAYOUT_PROP_H)) {
        lv_obj_set_size(obj, node->w, node->h);
    }
    if (node->scrollbar_mode != 0xffu) {
        lv_obj_set_scrollbar_mode(obj, (lv_scrollbar_mode_t)node->scrollbar_mode);
    }

    layout_apply_common_style(layout, obj, node);
    if (node->type == UI_LAYOUT_TYPE_SLIDER) {
        /* Only explicit fields override the active LVGL theme. */
        if (node->control_props & UI_LAYOUT_CONTROL_KNOB_COLOR) {
            lv_obj_set_style_bg_color(obj, lv_color_hex(node->knob_color), LV_PART_KNOB | LV_STATE_DEFAULT);
        }
        if (node->control_props & UI_LAYOUT_CONTROL_KNOB_OPA) {
            lv_obj_set_style_bg_opa(obj, node->knob_opa, LV_PART_KNOB | LV_STATE_DEFAULT);
        }
        if (node->control_props & UI_LAYOUT_CONTROL_KNOB_BORDER_COLOR) {
            lv_obj_set_style_border_color(obj, lv_color_hex(node->knob_border_color), LV_PART_KNOB | LV_STATE_DEFAULT);
        }
        if (node->control_props & UI_LAYOUT_CONTROL_KNOB_BORDER_WIDTH) {
            lv_obj_set_style_border_width(obj, node->knob_border_width, LV_PART_KNOB | LV_STATE_DEFAULT);
        }
        if (node->control_props & UI_LAYOUT_CONTROL_KNOB_RADIUS) {
            lv_obj_set_style_radius(obj, node->knob_radius, LV_PART_KNOB | LV_STATE_DEFAULT);
        }
        if (node->control_props & UI_LAYOUT_CONTROL_KNOB_PAD) {
            lv_obj_set_style_pad_all(obj, node->knob_pad, LV_PART_KNOB | LV_STATE_DEFAULT);
        }
        if (node->control_props & UI_LAYOUT_CONTROL_EXT_CLICK_AREA) {
            lv_obj_set_ext_click_area(obj, node->ext_click_area);
        }
    }

    if (node->type == UI_LAYOUT_TYPE_LABEL) {
        layout_apply_label_vertical_align(obj, node);
    }

    if (node->type == UI_LAYOUT_TYPE_LIST_ITEM) {
        lv_flex_align_t cross_align =
            node->text_vertical_align == UI_LAYOUT_TEXT_VERTICAL_TOP      ? LV_FLEX_ALIGN_START
            : node->text_vertical_align == UI_LAYOUT_TEXT_VERTICAL_BOTTOM ? LV_FLEX_ALIGN_END
                                                                          : LV_FLEX_ALIGN_CENTER;
        lv_obj_t *arrow = NULL;

        lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(obj, LV_FLEX_ALIGN_START, cross_align, LV_FLEX_ALIGN_CENTER);
        if (layout_node_has_image_source(layout_list_item_arrow_node(layout, index))) {
            arrow = lv_image_create(obj);
            if (arrow != NULL) {
                lv_obj_remove_flag(arrow, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_size(arrow, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
                lv_image_set_inner_align(arrow, LV_IMAGE_ALIGN_CONTAIN);
                lv_obj_set_style_opa(arrow, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
                layout->list_item_arrows[index] = arrow;
                layout_list_item_arrow_update_image(layout, index, arrow);
            }
        }
        text = layout_resolve_text(layout, node);
        if (text != NULL) {
            lv_obj_t *label = lv_label_create(obj);

            if (label != NULL) {
                lv_label_set_text(label, text);
                lv_obj_set_flex_grow(label, 1);
                lv_obj_set_height(label, LV_SIZE_CONTENT);
                if (node->long_mode != 0xffu) {
                    lv_label_set_long_mode(label, (lv_label_long_mode_t)node->long_mode);
                }
                lv_obj_set_style_text_align(label,
                                            (node->props & UI_LAYOUT_PROP_TEXT_ALIGN) != 0u
                                                ? (lv_text_align_t)node->text_align
                                                : LV_TEXT_ALIGN_CENTER,
                                            LV_PART_MAIN | LV_STATE_DEFAULT);
                if (node->font != NULL) {
                    font = layout_resolve_font(layout, node);
                    if (font != NULL) {
                        lv_obj_set_style_text_font(label, font, LV_PART_MAIN | LV_STATE_DEFAULT);
                    }
                }
                if (node->props & UI_LAYOUT_PROP_TEXT_COLOR) {
                    lv_obj_set_style_text_color(label, lv_color_hex(node->text_color),
                                                LV_PART_MAIN | LV_STATE_DEFAULT);
                }
                if (node->props & UI_LAYOUT_PROP_TEXT_OPA) {
                    lv_obj_set_style_text_opa(label, (lv_opa_t)node->text_opa,
                                              LV_PART_MAIN | LV_STATE_DEFAULT);
                }
                layout->list_item_labels[index] = label;
                layout_list_item_apply_text_color(layout, index, false);
            }
        }
    }

    if (node->type == UI_LAYOUT_TYPE_BUTTON) {
        layout_button_watch_state(layout, index, obj);
        layout_button_update_image(layout, index, obj);
        if (node->text != NULL) {
            text = layout_resolve_text(layout, node);
            if (text != NULL) {
                lv_obj_t *label = lv_label_create(obj);

                if (label != NULL) {
                    lv_label_set_text(label, text);
                    lv_obj_set_width(label, LV_PCT(100));
                    lv_obj_set_style_text_align(label,
                                                (node->props & UI_LAYOUT_PROP_TEXT_ALIGN) != 0u
                                                    ? (lv_text_align_t)node->text_align
                                                    : LV_TEXT_ALIGN_CENTER,
                                                LV_PART_MAIN | LV_STATE_DEFAULT);
                    if (node->font != NULL) {
                        font = layout_resolve_font(layout, node);
                        if (font != NULL) {
                            lv_obj_set_style_text_font(label, font,
                                                       LV_PART_MAIN | LV_STATE_DEFAULT);
                        }
                    }
                    if (node->props & UI_LAYOUT_PROP_TEXT_COLOR) {
                        lv_obj_set_style_text_color(label, lv_color_hex(node->text_color),
                                                    LV_PART_MAIN | LV_STATE_DEFAULT);
                    }
                    if (node->props & UI_LAYOUT_PROP_TEXT_OPA) {
                        lv_obj_set_style_text_opa(label, (lv_opa_t)node->text_opa,
                                                  LV_PART_MAIN | LV_STATE_DEFAULT);
                    }
                    lv_obj_align(label, layout_button_text_align(node), 0, 0);
                    layout->button_labels[index] = label;
                }
            }
        }
    }

    if (node->props & UI_LAYOUT_PROP_HIDDEN) {
        if (node->hidden) {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (node->props & UI_LAYOUT_PROP_CLICKABLE) {
        if (node->clickable) {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
        }
    }
    if (node->props & UI_LAYOUT_PROP_SCROLLABLE) {
        if (node->scrollable) {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
        } else {
            lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
        }
    }

    if (layout->error[0] != '\0') {
        return NULL;
    }
    return obj;
}

void ui_layout_reset_instantiate(ui_layout_t *layout)
{
    if (layout == NULL) {
        return;
    }
    if (layout->widgets[layout->root_index] != NULL &&
        lv_obj_is_valid(layout->widgets[layout->root_index])) {
        lv_obj_delete(layout->widgets[layout->root_index]);
    }
    memset(layout->widgets, 0, sizeof(layout->widgets));
    memset(layout->button_images, 0, sizeof(layout->button_images));
    memset(layout->button_labels, 0, sizeof(layout->button_labels));
    memset(layout->list_item_labels, 0, sizeof(layout->list_item_labels));
    memset(layout->list_item_arrows, 0, sizeof(layout->list_item_arrows));
    layout_button_state_contexts_free(layout);
}

typedef struct {
    const ui_layout_node_t *node;
    bool updating;
    lv_obj_t *obj;
    lv_display_t *display;
    uint32_t visibility;
    int32_t columns[UI_LAYOUT_MAX_NODES + 1];
    int32_t rows[UI_LAYOUT_MAX_NODES + 1];
} layout_grid_context_t;

static uint32_t layout_grid_visibility(lv_obj_t *obj)
{
    uint32_t value = 2166136261u;
    for (uint32_t index = 0; index < lv_obj_get_child_count(obj); index++)
        value = (value ^
                 (lv_obj_has_flag(lv_obj_get_child(obj, index), LV_OBJ_FLAG_HIDDEN) ? 1u : 2u)) *
                16777619u;
    return value;
}

static void layout_grid_update(lv_obj_t *obj, layout_grid_context_t *context)
{
    if (context->updating)
        return;
    context->updating = true;
    context->visibility = layout_grid_visibility(obj);
    uint32_t visible = 0;
    for (uint32_t index = 0; index < lv_obj_get_child_count(obj); index++) {
        lv_obj_t *child = lv_obj_get_child(obj, index);
        if (lv_obj_has_flag(child, LV_OBJ_FLAG_HIDDEN))
            continue;
        if (visible < (uint32_t)context->node->rows * context->node->columns) {
            lv_obj_set_grid_cell(child, LV_GRID_ALIGN_STRETCH, visible % context->node->columns, 1,
                                 LV_GRID_ALIGN_STRETCH, visible / context->node->columns, 1);
        }
        visible++;
    }
    context->updating = false;
}

static void layout_grid_display_refresh(lv_event_t *event)
{
    layout_grid_context_t *context = lv_event_get_user_data(event);
    if (context->visibility != layout_grid_visibility(context->obj))
        layout_grid_update(context->obj, context);
}

static void layout_grid_event(lv_event_t *event)
{
    layout_grid_context_t *context = lv_event_get_user_data(event);
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_DELETE) {
        lv_display_remove_event_cb_with_user_data(context->display, layout_grid_display_refresh,
                                                  context);
        free(context);
    } else if (code == LV_EVENT_CHILD_CHANGED)
        layout_grid_update(lv_event_get_target(event), context);
}

static bool layout_configure_container(lv_obj_t *obj, const ui_layout_node_t *node)
{
    if (node->container_mode == 0)
        return true;
    lv_obj_set_style_pad_left(obj, node->pad_left, 0);
    lv_obj_set_style_pad_right(obj, node->pad_right, 0);
    lv_obj_set_style_pad_top(obj, node->pad_top, 0);
    lv_obj_set_style_pad_bottom(obj, node->pad_bottom, 0);
    lv_obj_set_style_pad_row(obj, node->row_gap, 0);
    lv_obj_set_style_pad_column(obj, node->column_gap, 0);
    if (node->container_mode == 1) {
        layout_grid_context_t *context = calloc(1, sizeof(*context));
        if (context == NULL)
            return false;
        context->node = node;
        context->obj = obj;
        context->display = lv_obj_get_display(obj);
        lv_display_add_event_cb(context->display, layout_grid_display_refresh, LV_EVENT_REFR_START,
                                context);
        for (uint16_t index = 0; index < node->columns; index++)
            context->columns[index] = LV_GRID_FR(1);
        for (uint16_t index = 0; index < node->rows; index++)
            context->rows[index] = LV_GRID_FR(1);
        context->columns[node->columns] = LV_GRID_TEMPLATE_LAST;
        context->rows[node->rows] = LV_GRID_TEMPLATE_LAST;
        lv_obj_set_grid_dsc_array(obj, context->columns, context->rows);
        lv_obj_add_event_cb(obj, layout_grid_event, LV_EVENT_ALL, context);
        layout_grid_update(obj, context);
    } else {
        lv_obj_set_flex_flow(obj,
                             node->container_mode == 2 ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(obj, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    }
    return true;
}

/** 按钮仅向空白间隙扩展 12 个逻辑像素；相邻控件按矩形距离仲裁，原区域优先。 */
static uint8_t layout_touch_extension(const ui_layout_node_t *node)
{
    if (node->control_props & UI_LAYOUT_CONTROL_EXT_CLICK_AREA) {
        return node->ext_click_area;
    }
    return node->type == UI_LAYOUT_TYPE_BUTTON ? 12u : 0u;
}

static void layout_button_hit_test(lv_event_t *event)
{
    ui_layout_t *layout = lv_event_get_user_data(event);
    lv_obj_t *button = lv_event_get_target(event);
    lv_hit_test_info_t *hit = lv_event_get_param(event);
    lv_area_t area;
    lv_obj_get_coords(button, &area);
    if (hit->point->x >= area.x1 && hit->point->x <= area.x2 &&
        hit->point->y >= area.y1 && hit->point->y <= area.y2)
        return;
    int32_t dx = LV_MAX(LV_MAX(area.x1 - hit->point->x, hit->point->x - area.x2), 0);
    int32_t dy = LV_MAX(LV_MAX(area.y1 - hit->point->y, hit->point->y - area.y2), 0);
    int32_t distance = dx * dx + dy * dy;
    uint16_t own = 0;
    for (; own < layout->node_count && layout->widgets[own] != button; ++own) {}
    for (uint16_t index = 0; index < layout->node_count; ++index) {
        lv_obj_t *other = layout->widgets[index];
        if (other == NULL || other == button ||
            (layout->nodes[index].type != UI_LAYOUT_TYPE_BUTTON &&
             layout->nodes[index].type != UI_LAYOUT_TYPE_SLIDER) ||
            !lv_obj_has_flag(other, LV_OBJ_FLAG_CLICKABLE) ||
            !lv_obj_is_visible(other))
            continue;
        lv_obj_get_coords(other, &area);
        dx = LV_MAX(LV_MAX(area.x1 - hit->point->x, hit->point->x - area.x2), 0);
        dy = LV_MAX(LV_MAX(area.y1 - hit->point->y, hit->point->y - area.y2), 0);
        uint8_t extension = layout_touch_extension(&layout->nodes[index]);
        if (dx > extension || dy > extension) {
            continue;
        }
        int32_t competing = dx * dx + dy * dy;
        if (competing < distance || (competing == distance && index < own)) {
            hit->res = false;
            return;
        }
    }
}

static lv_obj_t *layout_instantiate_root(ui_layout_t *layout, uint16_t root_index, lv_obj_t *parent)
{
    uint64_t start;

    if (layout == NULL) {
        return NULL;
    }
    ui_layout_reset_instantiate(layout);
    layout->root_index = root_index;
    layout->error[0] = '\0';
    start = ui_layout_now_us();
    for (uint16_t i = 0u; i < layout->node_count; i++) {
        if (i < root_index || (i != root_index && layout->widgets[layout->nodes[i].parent] == NULL))
            continue;
        if (ui_layout_apply_node(layout, i, parent) == NULL) {
            if (layout->widgets[root_index] != NULL &&
                lv_obj_is_valid(layout->widgets[root_index])) {
                lv_obj_delete(layout->widgets[root_index]);
            }
            memset(layout->widgets, 0, sizeof(layout->widgets));
            return NULL;
        }
    }
    for (uint16_t i = 0; i < layout->node_count; i++) {
        ui_layout_node_t *node = &layout->nodes[i];
        if (layout->widgets[i] != NULL &&
            (node->type == UI_LAYOUT_TYPE_CONTAINER || node->type == UI_LAYOUT_TYPE_SCROLL_VIEW) &&
            !layout_configure_container(layout->widgets[i], node)) {
            ui_layout_set_error(layout, "cannot configure container '%s'", node->id);
            ui_layout_reset_instantiate(layout);
            return NULL;
        }
    }
    lv_obj_update_layout(layout->widgets[root_index]);
    for (uint16_t i = 0; i < layout->node_count; i++) {
        if (layout->widgets[i] != NULL && layout->nodes[i].type == UI_LAYOUT_TYPE_PAGER) {
            pager_set_vertical(layout->widgets[i], layout->nodes[i].direction != 0);
            pager_refresh(layout->widgets[i]);
        }
    }
    lv_obj_update_layout(layout->widgets[root_index]);
    for (uint16_t index = 0; index < layout->node_count; ++index) {
        lv_obj_t *button = layout->widgets[index];
        if (button != NULL && layout->nodes[index].type == UI_LAYOUT_TYPE_BUTTON) {
            uint8_t extension = layout_touch_extension(&layout->nodes[index]);
            lv_obj_set_ext_click_area(button, extension);
            if (extension != 0u) {
                lv_obj_add_flag(button, LV_OBJ_FLAG_ADV_HITTEST);
                lv_obj_add_event_cb(button, layout_button_hit_test, LV_EVENT_HIT_TEST, layout);
            }
        }
    }
    layout->stats.instantiate_us = ui_layout_now_us() - start;
    return layout->widgets[root_index];
}

lv_obj_t *ui_layout_instantiate_in(ui_layout_t *layout, lv_obj_t *parent)
{
    return layout_instantiate_root(layout, 0u, parent);
}

lv_obj_t *ui_layout_instantiate_fragment_in(ui_layout_t *layout, const char *bind_key,
                                            lv_obj_t *parent)
{
    const ui_layout_node_t *node = ui_layout_bind_node(layout, bind_key);
    lv_obj_t *root;
    if (layout == NULL)
        return NULL;
    if (node == NULL || node->type != UI_LAYOUT_TYPE_CONTAINER) {
        ui_layout_set_error(layout, "fragment requires a container bind: '%s'",
                            bind_key != NULL ? bind_key : "");
        return NULL;
    }
    root = layout_instantiate_root(layout, (uint16_t)(node - layout->nodes), parent);
    if (root != NULL)
        lv_obj_remove_flag(root, LV_OBJ_FLAG_HIDDEN);
    return root;
}

lv_obj_t *ui_layout_instantiate(ui_layout_t *layout)
{
    return ui_layout_instantiate_in(layout, NULL);
}

static void layout_apply_theme_node(ui_layout_t *layout, uint16_t index, ui_layout_theme_t theme)
{
    ui_layout_node_t *node = &layout->nodes[index];
    const ui_layout_theme_override_t *day = &node->themes[UI_LAYOUT_THEME_DAY];
    const ui_layout_theme_override_t *night = &node->themes[UI_LAYOUT_THEME_NIGHT];
    const ui_layout_theme_override_t *active = &node->themes[theme];
    uint32_t props = day->props | night->props;
    lv_style_selector_t main_sel = LV_PART_MAIN | LV_STATE_DEFAULT;
    lv_style_selector_t indicator_sel = LV_PART_INDICATOR | LV_STATE_DEFAULT;
    lv_obj_t *obj = layout->widgets[index];

    if (props == 0u || obj == NULL || !lv_obj_is_valid(obj)) {
        return;
    }

    if ((props & UI_LAYOUT_THEME_BG_COLOR) != 0u) {
        if ((active->props & UI_LAYOUT_THEME_BG_COLOR) != 0u) {
            lv_obj_set_style_bg_color(obj, lv_color_hex(active->bg_color), main_sel);
        } else if ((node->props & UI_LAYOUT_PROP_BG_COLOR) != 0u) {
            lv_obj_set_style_bg_color(obj, lv_color_hex(node->bg_color), main_sel);
        } else {
            lv_obj_remove_local_style_prop(obj, LV_STYLE_BG_COLOR, main_sel);
        }
    }
    if ((props & UI_LAYOUT_THEME_TEXT_COLOR) != 0u) {
        if ((active->props & UI_LAYOUT_THEME_TEXT_COLOR) != 0u) {
            lv_obj_set_style_text_color(obj, lv_color_hex(active->text_color), main_sel);
        } else if ((node->props & UI_LAYOUT_PROP_TEXT_COLOR) != 0u) {
            lv_obj_set_style_text_color(obj, lv_color_hex(node->text_color), main_sel);
        } else {
            lv_obj_remove_local_style_prop(obj, LV_STYLE_TEXT_COLOR, main_sel);
        }
    }
    if ((props & UI_LAYOUT_THEME_BORDER_COLOR) != 0u) {
        if ((active->props & UI_LAYOUT_THEME_BORDER_COLOR) != 0u) {
            lv_obj_set_style_border_color(obj, lv_color_hex(active->border_color), main_sel);
        } else if ((node->props & UI_LAYOUT_PROP_BORDER_COLOR) != 0u) {
            lv_obj_set_style_border_color(obj, lv_color_hex(node->border_color), main_sel);
        } else {
            lv_obj_remove_local_style_prop(obj, LV_STYLE_BORDER_COLOR, main_sel);
        }
    }
    if ((props & UI_LAYOUT_THEME_INDICATOR_COLOR) != 0u) {
        if ((active->props & UI_LAYOUT_THEME_INDICATOR_COLOR) != 0u) {
            lv_obj_set_style_bg_color(obj, lv_color_hex(active->indicator_color), indicator_sel);
        } else if ((node->props & UI_LAYOUT_PROP_INDICATOR_COLOR) != 0u) {
            lv_obj_set_style_bg_color(obj, lv_color_hex(node->indicator_color), indicator_sel);
        } else {
            lv_obj_remove_local_style_prop(obj, LV_STYLE_BG_COLOR, indicator_sel);
        }
    }
    if ((props & UI_LAYOUT_THEME_BG_OPA) != 0u) {
        if ((active->props & UI_LAYOUT_THEME_BG_OPA) != 0u) {
            lv_obj_set_style_bg_opa(obj, (lv_opa_t)active->bg_opa, main_sel);
        } else if ((node->props & UI_LAYOUT_PROP_BG_OPA) != 0u) {
            lv_obj_set_style_bg_opa(obj, (lv_opa_t)node->bg_opa, main_sel);
        } else {
            lv_obj_remove_local_style_prop(obj, LV_STYLE_BG_OPA, main_sel);
        }
    }
    if (node->type == UI_LAYOUT_TYPE_BUTTON) {
        bool has_bg_color = (active->props & UI_LAYOUT_THEME_BG_COLOR) != 0u ||
                            (node->props & UI_LAYOUT_PROP_BG_COLOR) != 0u;
        bool has_bg_opa = (active->props & UI_LAYOUT_THEME_BG_OPA) != 0u ||
                          (node->props & UI_LAYOUT_PROP_BG_OPA) != 0u;
        if (!has_bg_color) {
            lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, main_sel);
        } else if (!has_bg_opa) {
            lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, main_sel);
        }
    }
    if ((props & UI_LAYOUT_THEME_TEXT_OPA) != 0u) {
        if ((active->props & UI_LAYOUT_THEME_TEXT_OPA) != 0u) {
            lv_obj_set_style_text_opa(obj, (lv_opa_t)active->text_opa, main_sel);
        } else if ((node->props & UI_LAYOUT_PROP_TEXT_OPA) != 0u) {
            lv_obj_set_style_text_opa(obj, (lv_opa_t)node->text_opa, main_sel);
        } else {
            lv_obj_remove_local_style_prop(obj, LV_STYLE_TEXT_OPA, main_sel);
        }
    }
    if (node->type == UI_LAYOUT_TYPE_BUTTON) {
        layout_button_update_image(layout, index, obj);
    } else if ((props & UI_LAYOUT_THEME_SRC) != 0u &&
               (node->type == UI_LAYOUT_TYPE_IMAGE || node->type == UI_LAYOUT_TYPE_LIST_ITEM)) {
        if (node->type == UI_LAYOUT_TYPE_LIST_ITEM) {
            layout_list_item_arrow_update_image(layout, index, layout->list_item_arrows[index]);
        } else {
            const char *token =
                (active->props & UI_LAYOUT_THEME_SRC) != 0u ? active->src : node->src;
            char src_buf[512];
            const char *src = layout_resolve_image_token(layout, token, src_buf, sizeof(src_buf));
            if (layout->image_data[index] != NULL) {
                lv_image_set_src(obj, layout->image_data[index]);
            } else if (src != NULL) {
                lv_image_set_src(obj, src);
            }
        }
    }
}

ui_layout_theme_t ui_layout_get_theme(const ui_layout_t *layout)
{
    return layout != NULL ? layout->active_theme : UI_LAYOUT_THEME_NIGHT;
}
void ui_layout_apply_theme(ui_layout_t *layout, ui_layout_theme_t theme)
{
    if (layout == NULL || theme < UI_LAYOUT_THEME_DAY || theme >= UI_LAYOUT_THEME_COUNT) {
        return;
    }
    layout->active_theme = theme;
    for (uint16_t i = 0u; i < layout->node_count; i++) {
        layout_apply_theme_node(layout, i, theme);
    }
    for (uint16_t i = 0u; i < layout->node_count; i++) {
        if (layout->nodes[i].type == UI_LAYOUT_TYPE_LIST_ITEM) {
            layout_list_item_arrow_update_image(layout, i, layout->list_item_arrows[i]);
            layout_list_item_apply_text_color(layout, i, layout->list_item_selected[i] != 0u);
        }
    }
}

ui_layout_t *ui_layout_load_json_file(const char *path, const ui_layout_resolver_t *resolver,
                                      char *err, size_t err_cap)
{
    return ui_layout_json_load(path, resolver, err, err_cap);
}

ui_layout_t *ui_layout_load_uib_file(const char *path, const ui_layout_resolver_t *resolver,
                                     char *err, size_t err_cap)
{
    return ui_layout_uib_load(path, resolver, err, err_cap);
}
