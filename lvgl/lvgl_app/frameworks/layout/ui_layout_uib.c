#include "ui_layout_internal.h"

#include <stdlib.h>
#include <string.h>

#define UIB_THEME_SIZE_V3 36u

static uint16_t uib_u16(const unsigned char *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8u));
}

static int16_t uib_i16(const unsigned char *p)
{
    return (int16_t)uib_u16(p);
}

static uint32_t uib_u32(const unsigned char *p)
{
    return ((uint32_t)p[0]) | ((uint32_t)p[1] << 8u) | ((uint32_t)p[2] << 16u) |
           ((uint32_t)p[3] << 24u);
}

static bool uib_string(ui_layout_t *layout, uint32_t offset, const char **out, const char *what)
{
    const char *value;

    if (offset == 0u) {
        *out = layout->strings;
        return true;
    }
    value = ui_layout_string_at(layout, offset);
    if (value == NULL) {
        ui_layout_set_error(layout, "invalid %s string offset", what);
        return false;
    }
    *out = value;
    return true;
}

ui_layout_t *ui_layout_uib_load(const char *path, const ui_layout_resolver_t *resolver, char *err,
                                size_t err_cap)
{
    unsigned char *data = NULL;
    uint32_t size = 0u;
    uint32_t total;
    uint32_t string_size;
    uint32_t action_count;
    uint32_t action_bytes;
    uint32_t theme_count;
    uint32_t theme_size;
    uint32_t theme_bytes;
    uint32_t state_count;
    uint32_t state_bytes;
    uint32_t theme_state_count;
    uint32_t theme_state_bytes;
    uint64_t theme_state_total;
    uint32_t string_offset;
    uint32_t node_size;
    uint16_t version;
    uint32_t stored_sum;
    uint64_t load_start;
    ui_layout_t *layout;
    char local_error[224];

    if (ui_layout_read_file(path, &data, &size, err, err_cap) != 0) {
        return NULL;
    }
    if (size < UI_LAYOUT_UIB_HEADER_SIZE || memcmp(data, "UIB0", 4u) != 0) {
        free(data);
        if (err != NULL && err_cap > 0u)
            (void)snprintf(err, err_cap, "not a UIB0 layout");
        return NULL;
    }
    version = uib_u16(data + 4u);
    node_size = version >= 13u   ? UI_LAYOUT_UIB_NODE_SIZE
                : version >= 11u ? UI_LAYOUT_UIB_NODE_SIZE_V12
                : version >= 9u  ? UI_LAYOUT_UIB_NODE_SIZE_V10
                : version >= 8u  ? UI_LAYOUT_UIB_NODE_SIZE_V8
                                 : UI_LAYOUT_UIB_NODE_SIZE_V7;
    if (version < UI_LAYOUT_UIB_VERSION_MIN || version > UI_LAYOUT_UIB_VERSION ||
        uib_u16(data + 6u) != UI_LAYOUT_UIB_HEADER_SIZE || uib_u16(data + 10u) != node_size) {
        free(data);
        if (err != NULL && err_cap > 0u)
            (void)snprintf(err, err_cap, "unsupported UIB header");
        return NULL;
    }
    total = uib_u32(data + 16u);
    string_size = uib_u32(data + 12u);
    action_count = version >= 2u ? uib_u32(data + 20u) : 0u;
    action_bytes = action_count * UI_LAYOUT_UIB_ACTION_SIZE;
    theme_count = version >= 3u ? uib_u32(data + 28u) : 0u;
    theme_size = version >= 10u ? UI_LAYOUT_UIB_THEME_SIZE
                                : (version >= 4u ? UI_LAYOUT_UIB_THEME_SIZE_V4 : UIB_THEME_SIZE_V3);
    theme_bytes = theme_count * theme_size;
    string_offset = UI_LAYOUT_UIB_HEADER_SIZE + ((uint32_t)uib_u16(data + 8u) * node_size);
    state_count = 0u;
    if (version >= 6u && string_offset <= size) {
        for (uint16_t i = 0u; i < uib_u16(data + 8u) && i < UI_LAYOUT_MAX_NODES; i++) {
            state_count += uib_u16(data + UI_LAYOUT_UIB_HEADER_SIZE + ((size_t)i * node_size) + 6u);
        }
    }
    theme_state_total = 0u;
    if (version >= 7u && string_offset <= size) {
        for (uint16_t i = 0u; i < uib_u16(data + 8u) && i < UI_LAYOUT_MAX_NODES; i++) {
            uint32_t node_theme_states =
                uib_u32(data + UI_LAYOUT_UIB_HEADER_SIZE + ((size_t)i * node_size) + 8u);
            if (node_theme_states >
                (uint32_t)(UI_LAYOUT_THEME_COUNT * UI_LAYOUT_BUTTON_STATE_COUNT)) {
                theme_state_total = UINT64_MAX;
                break;
            }
            theme_state_total += node_theme_states;
        }
    }
    theme_state_count = theme_state_total > (uint64_t)(UI_LAYOUT_MAX_NODES * UI_LAYOUT_THEME_COUNT *
                                                       UI_LAYOUT_BUTTON_STATE_COUNT)
                            ? 0xffffffffu
                            : (uint32_t)theme_state_total;
    state_bytes = state_count * UI_LAYOUT_UIB_BUTTON_STATE_SIZE;
    theme_state_bytes = theme_state_count * UI_LAYOUT_UIB_THEME_STATE_SIZE;
    if (total != size || string_size == 0u || string_size > UI_LAYOUT_MAX_STRING_POOL ||
        action_count > UI_LAYOUT_MAX_EVENT_ACTIONS || theme_count > UI_LAYOUT_MAX_THEME_OVERRIDES ||
        theme_state_count >
            (UI_LAYOUT_MAX_NODES * UI_LAYOUT_THEME_COUNT * UI_LAYOUT_BUTTON_STATE_COUNT) ||
        uib_u16(data + 8u) == 0u || uib_u16(data + 8u) > UI_LAYOUT_MAX_NODES ||
        (uint64_t)string_offset + (uint64_t)string_size + (uint64_t)action_bytes +
                (uint64_t)theme_bytes + (uint64_t)state_bytes + (uint64_t)theme_state_bytes !=
            (uint64_t)size) {
        free(data);
        if (err != NULL && err_cap > 0u)
            (void)snprintf(err, err_cap, "invalid UIB size fields");
        return NULL;
    }
    stored_sum = uib_u32(data + 24u);
    if (stored_sum != 0u && stored_sum != ui_layout_fnv1a32(data + UI_LAYOUT_UIB_HEADER_SIZE,
                                                            size - UI_LAYOUT_UIB_HEADER_SIZE)) {
        free(data);
        if (err != NULL && err_cap > 0u)
            (void)snprintf(err, err_cap, "UIB checksum mismatch");
        return NULL;
    }
    if (data[string_offset + string_size - 1u] != 0u) {
        free(data);
        if (err != NULL && err_cap > 0u)
            (void)snprintf(err, err_cap, "UIB string pool is not terminated");
        return NULL;
    }

    layout = ui_layout_new();
    if (layout == NULL) {
        free(data);
        if (err != NULL && err_cap > 0u)
            (void)snprintf(err, err_cap, "out of memory");
        return NULL;
    }
    if (resolver != NULL) {
        layout->resolver = *resolver;
    }
    layout->stats.input_bytes = size;
    layout->stats.ram_peak_bytes = layout->stats.ram_retained_bytes + size;
    layout->node_count = uib_u16(data + 8u);
    memcpy(layout->strings, data + string_offset, string_size);
    layout->string_used = string_size;
    layout->strings[0] = '\0';

    load_start = ui_layout_now_us();
    for (uint16_t i = 0u; i < layout->node_count; i++) {
        const unsigned char *p = data + UI_LAYOUT_UIB_HEADER_SIZE + ((size_t)i * node_size);
        ui_layout_node_t *node = &layout->nodes[i];
        node->type = uib_u16(p + 0u);
        if (version < 12u && node->type > UI_LAYOUT_TYPE_PAGER) {
            ui_layout_set_error(layout, "node type requires UIB version 12");
            goto fail;
        }
        node->parent = uib_u16(p + 2u);
        node->depth = 0u;
        node->x = uib_i16(p + 12u);
        node->y = uib_i16(p + 14u);
        node->w = uib_i16(p + 16u);
        node->h = uib_i16(p + 18u);
        node->props = uib_u32(p + 20u);
        node->bg_color = uib_u32(p + 24u);
        node->text_color = uib_u32(p + 28u);
        node->border_color = uib_u32(p + 32u);
        node->indicator_color = uib_u32(p + 36u);
        node->bg_opa = p[64];
        node->text_opa = p[65];
        node->radius = p[66];
        node->border_width = p[67];
        node->border_opa = p[68];
        node->border_side = p[69];
        node->text_align = p[70];
        node->long_mode = p[71];
        node->pad_left = uib_i16(p + 72u);
        node->pad_top = uib_i16(p + 74u);
        node->pad_right = uib_i16(p + 76u);
        node->pad_bottom = uib_i16(p + 78u);
        node->pivot_x = uib_i16(p + 80u);
        node->pivot_y = uib_i16(p + 82u);
        node->offset_x = uib_i16(p + 84u);
        node->offset_y = uib_i16(p + 86u);
        node->rotation = uib_i16(p + 88u);
        node->scrollbar_mode = p[90];
        node->bar_mode = p[91];
        node->clickable = (int8_t)p[92];
        node->scrollable = (int8_t)p[93];
        node->reset_style = p[94];
        node->hidden = p[95];
        node->bar_min = uib_i16(p + 96u);
        node->bar_max = uib_i16(p + 98u);
        node->bar_value = uib_i16(p + 100u);
        node->events = uib_u16(p + 102u);
        node->text_vertical_align = version >= 8u ? p[104] : UI_LAYOUT_TEXT_VERTICAL_TOP;
        if (version >= 11u) {
            node->container_mode = p[116];
            node->direction = p[117];
            node->rows = uib_u16(p + 118u);
            node->columns = uib_u16(p + 120u);
            node->row_gap = uib_u16(p + 122u);
            node->column_gap = uib_u16(p + 124u);
        }
        if (version >= 13u) {
            node->knob_color = uib_u32(p + 128u);
            node->knob_border_color = uib_u32(p + 132u);
            node->knob_radius = uib_i16(p + 136u);
            node->knob_opa = p[138];
            node->knob_border_width = p[139];
            node->knob_pad = p[140];
            node->ext_click_area = p[141];
            node->control_props = p[142];
        }
        if (version >= 9u) {
            node->selected_text_color = uib_u32(p + 108u);
            node->idle_text_color = uib_u32(p + 112u);
        }

        if (!uib_string(layout, uib_u32(p + 40u), &node->id, "id") ||
            !uib_string(layout, uib_u32(p + 44u), &node->text, "text") ||
            !uib_string(layout, uib_u32(p + 48u), &node->src, "src") ||
            !uib_string(layout, uib_u32(p + 52u), &node->font, "font") ||
            !uib_string(layout, uib_u32(p + 56u), &node->bind, "bind") ||
            !uib_string(layout, uib_u32(p + 60u), &node->action, "action")) {
            (void)snprintf(local_error, sizeof(local_error), "%s", ui_layout_error(layout));
            free(data);
            ui_layout_destroy(layout);
            if (err != NULL && err_cap > 0u)
                (void)snprintf(err, err_cap, "%s", local_error);
            return NULL;
        }
        if (node->text != NULL && node->text[0] == '\0')
            node->text = NULL;
        if (node->src != NULL && node->src[0] == '\0')
            node->src = NULL;
        if (node->font != NULL && node->font[0] == '\0')
            node->font = NULL;
        if (node->bind != NULL && node->bind[0] == '\0')
            node->bind = NULL;
        if (node->action != NULL && node->action[0] == '\0')
            node->action = NULL;
    }
    if (action_count > 0u) {
        const unsigned char *table = data + string_offset + string_size;
        uint32_t a;

        for (a = 0u; a < action_count; a++) {
            const unsigned char *p = table + ((size_t)a * UI_LAYOUT_UIB_ACTION_SIZE);
            uint16_t node_index = uib_u16(p + 0u);
            uint16_t event_mask = uib_u16(p + 2u);
            uint32_t action_offset = uib_u32(p + 4u);
            const char *action = NULL;

            if (node_index >= layout->node_count || event_mask == 0u ||
                (event_mask & (uint16_t)(event_mask - 1u)) != 0u) {
                ui_layout_set_error(layout, "invalid event action table entry %u", (unsigned)a);
                goto fail;
            }
            if (!uib_string(layout, action_offset, &action, "event action") || action == NULL ||
                action[0] == '\0') {
                ui_layout_set_error(layout, "invalid event action string %u", (unsigned)a);
                goto fail;
            }
            if (!ui_layout_event_action_add(layout, node_index, event_mask, action)) {
                ui_layout_set_error(layout, "too many event action mappings");
                goto fail;
            }
        }
    }
    if (theme_count > 0u) {
        const unsigned char *table = data + string_offset + string_size + action_bytes;
        uint32_t t;

        for (t = 0u; t < theme_count; t++) {
            const unsigned char *p = table + ((size_t)t * theme_size);
            uint16_t node_index = uib_u16(p + 0u);
            uint8_t theme = p[2];
            uint32_t props = uib_u32(p + 4u);
            ui_layout_theme_override_t *ov;
            uint32_t previous;

            if (version < 4u) {
                uint32_t legacy_src = props & (1u << 8);
                props &= ~((1u << 6) | (1u << 7) | (1u << 8));
                if (legacy_src != 0u) {
                    props |= UI_LAYOUT_THEME_SRC;
                }
            }
            if (node_index >= layout->node_count || theme >= UI_LAYOUT_THEME_COUNT || props == 0u) {
                ui_layout_set_error(layout, "invalid theme table entry %u", (unsigned)t);
                goto fail;
            }
            for (previous = 0u; previous < t; previous++) {
                const unsigned char *q = table + ((size_t)previous * theme_size);
                if (uib_u16(q + 0u) == node_index && q[2] == theme) {
                    ui_layout_set_error(layout, "duplicate theme table entry %u", (unsigned)t);
                    goto fail;
                }
            }
            ov = &layout->nodes[node_index].themes[theme];
            ov->props = props;
            ov->bg_color = uib_u32(p + 8u);
            ov->text_color = uib_u32(p + 12u);
            ov->border_color = uib_u32(p + 16u);
            ov->indicator_color = uib_u32(p + 20u);
            if (version >= 10u) {
                ov->selected_text_color = uib_u32(p + 32u);
                ov->idle_text_color = uib_u32(p + 36u);
            }
            ov->bg_opa = version >= 4u ? p[28] : p[32];
            ov->text_opa = version >= 4u ? p[29] : p[33];
            ov->src = NULL;
            if ((props & UI_LAYOUT_THEME_SRC) != 0u) {
                uint32_t src_offset = version >= 4u ? uib_u32(p + 24u) : uib_u32(p + 28u);
                if (!uib_string(layout, src_offset, &ov->src, "theme src")) {
                    goto fail;
                }
                if (ov->src != NULL && ov->src[0] == '\0') {
                    ov->src = NULL;
                }
            }
        }
    }
    if (state_count > 0u) {
        const unsigned char *table =
            data + string_offset + string_size + action_bytes + theme_bytes;
        uint32_t s;

        for (s = 0u; s < state_count; s++) {
            const unsigned char *p = table + ((size_t)s * UI_LAYOUT_UIB_BUTTON_STATE_SIZE);
            uint16_t node_index = uib_u16(p + 0u);
            uint8_t state = p[2];
            uint32_t src_offset = uib_u32(p + 4u);
            const char *src = NULL;

            if (node_index >= layout->node_count || state >= UI_LAYOUT_BUTTON_STATE_COUNT) {
                ui_layout_set_error(layout, "invalid button state table entry %u", (unsigned)s);
                goto fail;
            }
            if (layout->nodes[node_index].state_images[state] != NULL) {
                ui_layout_set_error(layout, "duplicate button state table entry %u", (unsigned)s);
                goto fail;
            }
            if (!uib_string(layout, src_offset, &src, "button state image") || src == NULL ||
                src[0] == '\0') {
                ui_layout_set_error(layout, "invalid button state image %u", (unsigned)s);
                goto fail;
            }
            layout->nodes[node_index].state_images[state] = src;
        }
    }
    if (theme_state_count > 0u) {
        const unsigned char *table =
            data + string_offset + string_size + action_bytes + theme_bytes + state_bytes;
        uint32_t s;

        for (s = 0u; s < theme_state_count; s++) {
            const unsigned char *p = table + ((size_t)s * UI_LAYOUT_UIB_THEME_STATE_SIZE);
            uint16_t node_index = uib_u16(p + 0u);
            uint8_t theme = p[2];
            uint8_t state = p[3];
            uint32_t src_offset = uib_u32(p + 4u);
            ui_layout_theme_override_t *ov;
            const char *src = NULL;
            uint32_t previous;

            if (node_index >= layout->node_count || theme >= UI_LAYOUT_THEME_COUNT ||
                state >= UI_LAYOUT_BUTTON_STATE_COUNT) {
                ui_layout_set_error(layout, "invalid theme state table entry %u", (unsigned)s);
                goto fail;
            }
            ov = &layout->nodes[node_index].themes[theme];
            if ((ov->props & UI_LAYOUT_THEME_STATE_IMAGES) == 0u) {
                ui_layout_set_error(layout, "theme state table entry %u lacks state_images",
                                    (unsigned)s);
                goto fail;
            }
            if (ov->state_images[state] != NULL) {
                ui_layout_set_error(layout, "duplicate theme state table entry %u", (unsigned)s);
                goto fail;
            }
            for (previous = 0u; previous < s; previous++) {
                const unsigned char *q =
                    table + ((size_t)previous * UI_LAYOUT_UIB_THEME_STATE_SIZE);
                if (uib_u16(q + 0u) == node_index && q[2] == theme && q[3] == state) {
                    ui_layout_set_error(layout, "duplicate theme state table entry %u",
                                        (unsigned)s);
                    goto fail;
                }
            }
            if (!uib_string(layout, src_offset, &src, "theme button state image") || src == NULL ||
                src[0] == '\0') {
                ui_layout_set_error(layout, "invalid theme button state image %u", (unsigned)s);
                goto fail;
            }
            ov->state_images[state] = src;
        }
    }
    if (!ui_layout_validate_model(layout)) {
        goto fail;
    }
    layout->stats.load_us = ui_layout_now_us() - load_start;
    free(data);
    return layout;

fail:
    (void)snprintf(local_error, sizeof(local_error), "%s", ui_layout_error(layout));
    free(data);
    ui_layout_destroy(layout);
    if (err != NULL && err_cap > 0u)
        (void)snprintf(err, err_cap, "%s", local_error);
    return NULL;
}
