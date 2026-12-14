#include "ui_layout_internal.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    ui_layout_t *layout;
    const char *begin;
    const char *p;
    const char *end;
} json_parser_t;

static void json_error(json_parser_t *parser, const char *message)
{
    const char *q;
    unsigned line = 1u;
    unsigned col = 1u;

    if (parser->layout->error[0] != '\0') {
        return;
    }
    for (q = parser->begin; q < parser->p && q < parser->end; q++) {
        if (*q == '\n') {
            line++;
            col = 1u;
        } else {
            col++;
        }
    }
    ui_layout_set_error(parser->layout, "JSON line %u col %u: %s", line, col, message);
}

static void json_skip_ws(json_parser_t *parser)
{
    while (parser->p < parser->end) {
        char c = *parser->p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            parser->p++;
        } else {
            break;
        }
    }
}

static bool json_peek(json_parser_t *parser, char expected)
{
    json_skip_ws(parser);
    return parser->p < parser->end && *parser->p == expected;
}

static bool json_expect(json_parser_t *parser, char expected, const char *message)
{
    if (!json_peek(parser, expected)) {
        json_error(parser, message);
        return false;
    }
    parser->p++;
    return true;
}

static bool json_hex4(json_parser_t *parser, uint32_t *out)
{
    uint32_t value = 0u;
    for (unsigned i = 0u; i < 4u; i++) {
        char c;
        if (parser->p >= parser->end) {
            json_error(parser, "truncated unicode escape");
            return false;
        }
        c = *parser->p++;
        value <<= 4u;
        if (c >= '0' && c <= '9') {
            value |= (uint32_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            value |= (uint32_t)(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            value |= (uint32_t)(c - 'A' + 10);
        } else {
            json_error(parser, "invalid unicode escape");
            return false;
        }
    }
    *out = value;
    return true;
}

static bool json_utf8_put(char *out, size_t cap, size_t *used, uint32_t cp)
{
    if (cp <= 0x7fu) {
        if (*used + 1u >= cap) {
            return false;
        }
        out[(*used)++] = (char)cp;
    } else if (cp <= 0x7ffu) {
        if (*used + 2u >= cap) {
            return false;
        }
        out[(*used)++] = (char)(0xc0u | (cp >> 6u));
        out[(*used)++] = (char)(0x80u | (cp & 0x3fu));
    } else if (cp <= 0xffffu) {
        if (*used + 3u >= cap) {
            return false;
        }
        out[(*used)++] = (char)(0xe0u | (cp >> 12u));
        out[(*used)++] = (char)(0x80u | ((cp >> 6u) & 0x3fu));
        out[(*used)++] = (char)(0x80u | (cp & 0x3fu));
    } else if (cp <= 0x10ffffu) {
        if (*used + 4u >= cap) {
            return false;
        }
        out[(*used)++] = (char)(0xf0u | (cp >> 18u));
        out[(*used)++] = (char)(0x80u | ((cp >> 12u) & 0x3fu));
        out[(*used)++] = (char)(0x80u | ((cp >> 6u) & 0x3fu));
        out[(*used)++] = (char)(0x80u | (cp & 0x3fu));
    } else {
        return false;
    }
    return true;
}

static bool json_parse_string_buf(json_parser_t *parser, char *out, size_t cap)
{
    size_t used = 0u;

    if (cap == 0u) {
        json_error(parser, "string buffer is empty");
        return false;
    }
    if (!json_expect(parser, '"', "expected string")) {
        return false;
    }
    while (parser->p < parser->end) {
        char c = *parser->p++;
        if (c == '"') {
            out[used] = '\0';
            return true;
        }
        if ((unsigned char)c < 0x20u) {
            json_error(parser, "control character in string");
            return false;
        }
        if (c != '\\') {
            if (used + 1u >= cap) {
                json_error(parser, "string is too long");
                return false;
            }
            out[used++] = c;
            continue;
        }
        if (parser->p >= parser->end) {
            json_error(parser, "truncated escape");
            return false;
        }
        c = *parser->p++;
        switch (c) {
        case '"':
        case '\\':
        case '/':
            c = c;
            break;
        case 'b':
            c = '\b';
            break;
        case 'f':
            c = '\f';
            break;
        case 'n':
            c = '\n';
            break;
        case 'r':
            c = '\r';
            break;
        case 't':
            c = '\t';
            break;
        case 'u': {
            uint32_t cp;
            if (!json_hex4(parser, &cp)) {
                return false;
            }
            if (cp >= 0xd800u && cp <= 0xdbffu) {
                uint32_t low;
                if (parser->p + 2u > parser->end || parser->p[0] != '\\' || parser->p[1] != 'u') {
                    json_error(parser, "missing low surrogate");
                    return false;
                }
                parser->p += 2u;
                if (!json_hex4(parser, &low) || low < 0xdc00u || low > 0xdfffu) {
                    json_error(parser, "invalid low surrogate");
                    return false;
                }
                cp = 0x10000u + ((cp - 0xd800u) << 10u) + (low - 0xdc00u);
            } else if (cp >= 0xdc00u && cp <= 0xdfffu) {
                json_error(parser, "unpaired low surrogate");
                return false;
            }
            if (cp == 0u) {
                json_error(parser, "NUL is not supported in strings");
                return false;
            }
            if (!json_utf8_put(out, cap, &used, cp)) {
                json_error(parser, "string is too long");
                return false;
            }
            continue;
        }
        default:
            json_error(parser, "invalid escape");
            return false;
        }
        if (used + 1u >= cap) {
            json_error(parser, "string is too long");
            return false;
        }
        out[used++] = c;
    }
    json_error(parser, "unterminated string");
    return false;
}

static const char *json_parse_string(json_parser_t *parser)
{
    char buffer[1024];
    const char *interned;
    if (!json_parse_string_buf(parser, buffer, sizeof(buffer))) {
        return NULL;
    }
    interned = ui_layout_intern(parser->layout, buffer);
    if (interned == NULL) {
        json_error(parser, "cannot intern string");
    }
    return interned;
}

static bool json_skip_value(json_parser_t *parser);

static bool json_skip_string(json_parser_t *parser)
{
    if (!json_expect(parser, '"', "expected string")) {
        return false;
    }
    while (parser->p < parser->end) {
        char c = *parser->p++;
        if (c == '"') {
            return true;
        }
        if ((unsigned char)c < 0x20u) {
            json_error(parser, "control character in string");
            return false;
        }
        if (c == '\\') {
            if (parser->p >= parser->end) {
                json_error(parser, "truncated escape");
                return false;
            }
            parser->p++;
        }
    }
    json_error(parser, "unterminated string");
    return false;
}

static bool json_skip_object(json_parser_t *parser)
{
    if (!json_expect(parser, '{', "expected object")) {
        return false;
    }
    if (json_peek(parser, '}')) {
        parser->p++;
        return true;
    }
    for (;;) {
        if (!json_skip_string(parser)) {
            return false;
        }
        if (!json_expect(parser, ':', "expected colon")) {
            return false;
        }
        if (!json_skip_value(parser)) {
            return false;
        }
        if (json_peek(parser, '}')) {
            parser->p++;
            return true;
        }
        if (!json_expect(parser, ',', "expected ',' or '}'")) {
            return false;
        }
    }
}

static bool json_skip_array(json_parser_t *parser)
{
    if (!json_expect(parser, '[', "expected array")) {
        return false;
    }
    if (json_peek(parser, ']')) {
        parser->p++;
        return true;
    }
    for (;;) {
        if (!json_skip_value(parser)) {
            return false;
        }
        if (json_peek(parser, ']')) {
            parser->p++;
            return true;
        }
        if (!json_expect(parser, ',', "expected ',' or ']'")) {
            return false;
        }
    }
}

static bool json_skip_number(json_parser_t *parser)
{
    const char *start;

    json_skip_ws(parser);
    start = parser->p;
    if (parser->p < parser->end && *parser->p == '-') {
        parser->p++;
    }
    while (parser->p < parser->end && *parser->p >= '0' && *parser->p <= '9') {
        parser->p++;
    }
    if (parser->p < parser->end && *parser->p == '.') {
        parser->p++;
        while (parser->p < parser->end && *parser->p >= '0' && *parser->p <= '9') {
            parser->p++;
        }
    }
    if (parser->p < parser->end && (*parser->p == 'e' || *parser->p == 'E')) {
        parser->p++;
        if (parser->p < parser->end && (*parser->p == '+' || *parser->p == '-')) {
            parser->p++;
        }
        while (parser->p < parser->end && *parser->p >= '0' && *parser->p <= '9') {
            parser->p++;
        }
    }
    if (parser->p == start) {
        json_error(parser, "expected number");
        return false;
    }
    return true;
}

static bool json_skip_value(json_parser_t *parser)
{
    char c;

    json_skip_ws(parser);
    if (parser->p >= parser->end) {
        json_error(parser, "unexpected end of JSON");
        return false;
    }
    c = *parser->p;
    if (c == '"') {
        return json_skip_string(parser);
    }
    if (c == '{') {
        return json_skip_object(parser);
    }
    if (c == '[') {
        return json_skip_array(parser);
    }
    if (c == 't' || c == 'f') {
        if (c == 't' && parser->end - parser->p >= 4 && strncmp(parser->p, "true", 4u) == 0) {
            parser->p += 4;
            return true;
        }
        if (c == 'f' && parser->end - parser->p >= 5 && strncmp(parser->p, "false", 5u) == 0) {
            parser->p += 5;
            return true;
        }
        json_error(parser, "expected boolean");
        return false;
    }
    if (c == 'n') {
        if (parser->end - parser->p >= 4 && strncmp(parser->p, "null", 4u) == 0) {
            parser->p += 4;
            return true;
        }
        json_error(parser, "expected null");
        return false;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        return json_skip_number(parser);
    }
    json_error(parser, "unexpected value");
    return false;
}

static bool json_parse_event_name(json_parser_t *parser, uint16_t *out)
{
    char name[32];
    uint16_t mask;

    if (!json_parse_string_buf(parser, name, sizeof(name))) {
        return false;
    }
    mask = ui_layout_event_mask_from_name(name);
    if (mask == 0u) {
        json_error(parser, "unknown event name");
        return false;
    }
    *out = mask;
    return true;
}

static bool json_parse_event_list(json_parser_t *parser, uint16_t *out)
{
    uint16_t mask = 0u;

    if (!json_expect(parser, '[', "expected events array")) {
        return false;
    }
    if (json_peek(parser, ']')) {
        json_error(parser, "events must not be empty");
        return false;
    }
    for (;;) {
        uint16_t bit;
        if (!json_parse_event_name(parser, &bit)) {
            return false;
        }
        mask |= bit;
        if (json_peek(parser, ']')) {
            parser->p++;
            break;
        }
        if (!json_expect(parser, ',', "expected ',' or ']'")) {
            return false;
        }
    }
    *out = mask;
    return true;
}

static bool json_parse_event_action_map(json_parser_t *parser, uint16_t node_index,
                                        uint16_t *out_mask)
{
    uint16_t mask = 0u;

    if (!json_expect(parser, '{', "expected events object")) {
        return false;
    }
    if (json_peek(parser, '}')) {
        json_error(parser, "events object must not be empty");
        return false;
    }
    for (;;) {
        char name[32];
        uint16_t bit;
        const char *action;

        if (!json_parse_string_buf(parser, name, sizeof(name))) {
            return false;
        }
        bit = ui_layout_event_mask_from_name(name);
        if (bit == 0u) {
            json_error(parser, "unknown event name");
            return false;
        }
        if (!json_expect(parser, ':', "expected colon")) {
            return false;
        }
        action = json_parse_string(parser);
        if (action == NULL || action[0] == '\0') {
            json_error(parser, "event action must be a non-empty string");
            return false;
        }
        if (ui_layout_event_action_find(parser->layout, node_index, bit) != NULL) {
            json_error(parser, "duplicate event in events object");
            return false;
        }
        if (!ui_layout_event_action_add(parser->layout, node_index, bit, action)) {
            json_error(parser, "cannot add event action");
            return false;
        }
        mask |= bit;
        if (json_peek(parser, '}')) {
            parser->p++;
            break;
        }
        if (!json_expect(parser, ',', "expected ',' or '}'")) {
            return false;
        }
    }
    *out_mask = mask;
    return true;
}

static bool json_parse_uint32(json_parser_t *parser, uint32_t *out)
{
    uint64_t value = 0u;
    bool digits = false;

    json_skip_ws(parser);
    if (parser->p >= parser->end) {
        json_error(parser, "expected number");
        return false;
    }
    while (parser->p < parser->end && *parser->p >= '0' && *parser->p <= '9') {
        digits = true;
        value = (value * 10u) + (uint64_t)(*parser->p - '0');
        if (value > 0xffffffffULL) {
            json_error(parser, "number out of range");
            return false;
        }
        parser->p++;
    }
    if (!digits) {
        json_error(parser, "expected unsigned integer");
        return false;
    }
    if (parser->p < parser->end && (*parser->p == '.' || *parser->p == 'e' || *parser->p == 'E')) {
        json_error(parser, "floating point is not supported");
        return false;
    }
    *out = (uint32_t)value;
    return true;
}

static bool json_parse_int32(json_parser_t *parser, int32_t *out)
{
    bool negative = false;
    uint32_t value;
    int32_t result;

    json_skip_ws(parser);
    if (parser->p < parser->end && *parser->p == '-') {
        negative = true;
        parser->p++;
    }
    if (!json_parse_uint32(parser, &value)) {
        return false;
    }
    if (negative) {
        if (value > 2147483648u) {
            json_error(parser, "integer out of range");
            return false;
        }
        result = (int32_t)(-(int64_t)value);
    } else {
        if (value > 2147483647u) {
            json_error(parser, "integer out of range");
            return false;
        }
        result = (int32_t)value;
    }
    *out = result;
    return true;
}

static bool json_parse_bool(json_parser_t *parser, bool *out)
{
    json_skip_ws(parser);
    if (parser->end - parser->p >= 4 && strncmp(parser->p, "true", 4u) == 0) {
        parser->p += 4;
        *out = true;
        return true;
    }
    if (parser->end - parser->p >= 5 && strncmp(parser->p, "false", 5u) == 0) {
        parser->p += 5;
        *out = false;
        return true;
    }
    json_error(parser, "expected boolean");
    return false;
}

static bool json_parse_i16(json_parser_t *parser, int16_t *out, int32_t min, int32_t max)
{
    int32_t value;
    if (!json_parse_int32(parser, &value)) {
        return false;
    }
    if (value < min || value > max) {
        json_error(parser, "integer out of range");
        return false;
    }
    *out = (int16_t)value;
    return true;
}

static bool json_parse_u8(json_parser_t *parser, uint8_t *out, int32_t min, int32_t max)
{
    int32_t value;
    if (!json_parse_int32(parser, &value)) {
        return false;
    }
    if (value < min || value > max) {
        json_error(parser, "value out of range");
        return false;
    }
    *out = (uint8_t)value;
    return true;
}

static bool json_parse_color(json_parser_t *parser, uint32_t *out)
{
    if (json_peek(parser, '"')) {
        char text[32];
        char *endptr = NULL;
        unsigned long value;
        if (!json_parse_string_buf(parser, text, sizeof(text))) {
            return false;
        }
        if (text[0] == '#') {
            value = strtoul(text + 1, &endptr, 16);
        } else if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
            value = strtoul(text + 2, &endptr, 16);
        } else {
            json_error(parser, "invalid color string");
            return false;
        }
        if (endptr == NULL || *endptr != '\0' || value > 0xffffffffUL) {
            json_error(parser, "invalid color value");
            return false;
        }
        *out = (uint32_t)value;
        return true;
    } else {
        uint32_t value;
        if (!json_parse_uint32(parser, &value)) {
            return false;
        }
        *out = value;
        return true;
    }
}

static bool json_parse_enum_string(json_parser_t *parser, const char *const *names,
                                   const int32_t *values, size_t count, int32_t *out)
{
    char text[64];
    if (!json_parse_string_buf(parser, text, sizeof(text))) {
        return false;
    }
    for (size_t i = 0u; i < count; i++) {
        if (strcmp(text, names[i]) == 0) {
            *out = values[i];
            return true;
        }
    }
    json_error(parser, "unknown enum value");
    return false;
}

static bool json_parse_text_align(json_parser_t *parser, uint8_t *out)
{
    static const char *const names[] = {"auto", "left", "center", "right"};
    static const int32_t values[] = {0, 1, 2, 3};
    int32_t value;
    if (!json_parse_enum_string(parser, names, values, 4u, &value)) {
        return false;
    }
    *out = (uint8_t)value;
    return true;
}

static bool json_parse_text_vertical_align(json_parser_t *parser, uint8_t *out)
{
    static const char *const names[] = {"top", "center", "bottom"};
    static const int32_t values[] = {UI_LAYOUT_TEXT_VERTICAL_TOP, UI_LAYOUT_TEXT_VERTICAL_CENTER,
                                     UI_LAYOUT_TEXT_VERTICAL_BOTTOM};
    int32_t value;
    if (!json_parse_enum_string(parser, names, values, 3u, &value)) {
        return false;
    }
    *out = (uint8_t)value;
    return true;
}

static bool json_parse_long_mode(json_parser_t *parser, uint8_t *out)
{
    static const char *const names[] = {"wrap", "dots", "scroll", "scroll_circular", "clip"};
    static const int32_t values[] = {0, 1, 2, 3, 4};
    int32_t value;
    if (!json_parse_enum_string(parser, names, values, 5u, &value)) {
        return false;
    }
    *out = (uint8_t)value;
    return true;
}

static bool json_parse_scrollbar_mode(json_parser_t *parser, uint8_t *out)
{
    static const char *const names[] = {"off", "on", "active", "auto"};
    static const int32_t values[] = {0, 1, 2, 3};
    int32_t value;
    if (!json_parse_enum_string(parser, names, values, 4u, &value)) {
        return false;
    }
    *out = (uint8_t)value;
    return true;
}

static bool json_parse_border_side(json_parser_t *parser, uint8_t *out)
{
    char text[64];
    unsigned value = 0u;
    const char *part;

    if (!json_peek(parser, '"')) {
        int32_t numeric;
        if (!json_parse_int32(parser, &numeric) || numeric < 0 || numeric > 31) {
            json_error(parser, "invalid border_side");
            return false;
        }
        *out = (uint8_t)numeric;
        return true;
    }
    if (!json_parse_string_buf(parser, text, sizeof(text))) {
        return false;
    }
    part = text;
    while (*part != '\0') {
        const char *end = strchr(part, '|');
        size_t length = end ? (size_t)(end - part) : strlen(part);
        if (length == 6u && strncmp(part, "bottom", 6u) == 0) {
            value |= 1u;
        } else if (length == 3u && strncmp(part, "top", 3u) == 0) {
            value |= 2u;
        } else if (length == 4u && strncmp(part, "left", 4u) == 0) {
            value |= 4u;
        } else if (length == 5u && strncmp(part, "right", 5u) == 0) {
            value |= 8u;
        } else if (length == 4u && strncmp(part, "full", 4u) == 0) {
            value |= 15u;
        } else if (length == 4u && strncmp(part, "none", 4u) == 0) {
            value |= 0u;
        } else if (length == 8u && strncmp(part, "internal", 8u) == 0) {
            value |= 16u;
        } else {
            json_error(parser, "invalid border_side");
            return false;
        }
        if (end == NULL) {
            break;
        }
        part = end + 1;
    }
    *out = (uint8_t)value;
    return true;
}

static bool json_parse_type(json_parser_t *parser, uint16_t *out)
{
    static const char *const names[] = {"screen", "container", "label",      "image",
                                        "bar",    "button",    "list",       "list_item",
                                        "pager",  "slider",    "scroll_view"};
    static const int32_t values[] = {
        UI_LAYOUT_TYPE_SCREEN, UI_LAYOUT_TYPE_CONTAINER,  UI_LAYOUT_TYPE_LABEL,
        UI_LAYOUT_TYPE_IMAGE,  UI_LAYOUT_TYPE_BAR,        UI_LAYOUT_TYPE_BUTTON,
        UI_LAYOUT_TYPE_LIST,   UI_LAYOUT_TYPE_LIST_ITEM,  UI_LAYOUT_TYPE_PAGER,
        UI_LAYOUT_TYPE_SLIDER, UI_LAYOUT_TYPE_SCROLL_VIEW};
    int32_t value;
    if (!json_parse_enum_string(parser, names, values, sizeof(names) / sizeof(names[0]), &value)) {
        return false;
    }
    *out = (uint16_t)value;
    return true;
}

static int json_find_node_by_id(const ui_layout_t *layout, const char *id)
{
    for (uint16_t i = 0u; i < layout->node_count; i++) {
        if (layout->nodes[i].id != NULL && strcmp(layout->nodes[i].id, id) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static bool json_parse_pair(json_parser_t *parser, int16_t *a, int16_t *b, int32_t min, int32_t max)
{
    if (!json_expect(parser, '[', "expected array")) {
        return false;
    }
    if (!json_parse_i16(parser, a, min, max)) {
        return false;
    }
    if (!json_expect(parser, ',', "expected comma")) {
        return false;
    }
    if (!json_parse_i16(parser, b, min, max)) {
        return false;
    }
    return json_expect(parser, ']', "expected closing bracket");
}

static int json_theme_index(const char *name)
{
    if (name != NULL && strcmp(name, "day") == 0) {
        return UI_LAYOUT_THEME_DAY;
    }
    if (name != NULL && strcmp(name, "night") == 0) {
        return UI_LAYOUT_THEME_NIGHT;
    }
    return -1;
}

static int json_button_state_index(const char *name)
{
    if (name != NULL && strcmp(name, "released") == 0) {
        return UI_LAYOUT_BUTTON_STATE_RELEASED;
    }
    if (name != NULL && strcmp(name, "pressed") == 0) {
        return UI_LAYOUT_BUTTON_STATE_PRESSED;
    }
    if (name != NULL && strcmp(name, "focused") == 0) {
        return UI_LAYOUT_BUTTON_STATE_FOCUSED;
    }
    if (name != NULL && strcmp(name, "disabled") == 0) {
        return UI_LAYOUT_BUTTON_STATE_DISABLED;
    }
    return -1;
}

static bool json_parse_state_images(json_parser_t *parser,
                                    const char *images[UI_LAYOUT_BUTTON_STATE_COUNT])
{
    uint8_t seen = 0u;

    if (!json_expect(parser, '{', "expected state_images object")) {
        return false;
    }
    if (json_peek(parser, '}')) {
        json_error(parser, "state_images object must not be empty");
        return false;
    }
    for (;;) {
        char key[32];
        int state;
        const char *src;

        if (!json_parse_string_buf(parser, key, sizeof(key))) {
            return false;
        }
        state = json_button_state_index(key);
        if (state < 0) {
            json_error(parser, "unknown button state");
            return false;
        }
        if ((seen & (uint8_t)(1u << (uint8_t)state)) != 0u) {
            json_error(parser, "duplicate button state image");
            return false;
        }
        seen |= (uint8_t)(1u << (uint8_t)state);
        if (!json_expect(parser, ':', "expected colon")) {
            return false;
        }
        src = json_parse_string(parser);
        if (src == NULL || src[0] == '\0') {
            json_error(parser, "button state image must be a non-empty string");
            return false;
        }
        images[state] = src;
        if (json_peek(parser, '}')) {
            parser->p++;
            break;
        }
        if (!json_expect(parser, ',', "expected ',' or '}'")) {
            return false;
        }
    }
    return true;
}

static bool json_parse_theme_override(json_parser_t *parser, uint16_t index, uint8_t theme)
{
    ui_layout_node_t *node = &parser->layout->nodes[index];
    ui_layout_theme_override_t *ov = &node->themes[theme];
    bool saw_state_images = false;

    if (!json_expect(parser, '{', "expected theme object")) {
        return false;
    }
    while (!json_peek(parser, '}')) {
        char key[64];
        if (!json_parse_string_buf(parser, key, sizeof(key))) {
            return false;
        }
        if (!json_expect(parser, ':', "expected colon")) {
            return false;
        }
        if (strcmp(key, "bg_color") == 0) {
            if (!json_parse_color(parser, &ov->bg_color))
                return false;
            ov->props |= UI_LAYOUT_THEME_BG_COLOR;
        } else if (strcmp(key, "text_color") == 0) {
            if (!json_parse_color(parser, &ov->text_color))
                return false;
            ov->props |= UI_LAYOUT_THEME_TEXT_COLOR;
        } else if (strcmp(key, "border_color") == 0) {
            if (!json_parse_color(parser, &ov->border_color))
                return false;
            ov->props |= UI_LAYOUT_THEME_BORDER_COLOR;
        } else if (strcmp(key, "indicator_color") == 0) {
            if (!json_parse_color(parser, &ov->indicator_color))
                return false;
            ov->props |= UI_LAYOUT_THEME_INDICATOR_COLOR;
        } else if (strcmp(key, "selected_text_color") == 0) {
            if (!json_parse_color(parser, &ov->selected_text_color))
                return false;
            ov->props |= UI_LAYOUT_THEME_SELECTED_TEXT_COLOR;
        } else if (strcmp(key, "idle_text_color") == 0) {
            if (!json_parse_color(parser, &ov->idle_text_color))
                return false;
            ov->props |= UI_LAYOUT_THEME_IDLE_TEXT_COLOR;
        } else if (strcmp(key, "bg_opa") == 0) {
            if (!json_parse_u8(parser, &ov->bg_opa, 0, 255))
                return false;
            ov->props |= UI_LAYOUT_THEME_BG_OPA;
        } else if (strcmp(key, "text_opa") == 0) {
            if (!json_parse_u8(parser, &ov->text_opa, 0, 255))
                return false;
            ov->props |= UI_LAYOUT_THEME_TEXT_OPA;
        } else if (strcmp(key, "src") == 0) {
            ov->src = json_parse_string(parser);
            if (ov->src == NULL)
                return false;
            ov->props |= UI_LAYOUT_THEME_SRC;
        } else if (strcmp(key, "state_images") == 0) {
            if (saw_state_images) {
                json_error(parser, "duplicate theme state_images property");
                return false;
            }
            saw_state_images = true;
            if (!json_parse_state_images(parser, ov->state_images))
                return false;
            ov->props |= UI_LAYOUT_THEME_STATE_IMAGES;
        } else {
            json_error(parser, "unknown theme property");
            return false;
        }
        if (!json_peek(parser, '}')) {
            if (!json_expect(parser, ',', "expected comma"))
                return false;
        }
    }
    return json_expect(parser, '}', "expected closing brace");
}

static bool json_parse_themes(json_parser_t *parser, uint16_t index)
{
    uint8_t seen = 0u;

    if (!json_expect(parser, '{', "expected themes object")) {
        return false;
    }
    while (!json_peek(parser, '}')) {
        char key[32];
        int theme;
        if (!json_parse_string_buf(parser, key, sizeof(key))) {
            return false;
        }
        theme = json_theme_index(key);
        if (theme < 0) {
            json_error(parser, "unknown theme name");
            return false;
        }
        if ((seen & (1u << (uint8_t)theme)) != 0u) {
            json_error(parser, "duplicate theme override");
            return false;
        }
        seen |= (uint8_t)(1u << (uint8_t)theme);
        if (!json_expect(parser, ':', "expected colon")) {
            return false;
        }
        if (!json_parse_theme_override(parser, index, (uint8_t)theme)) {
            return false;
        }
        if (!json_peek(parser, '}')) {
            if (!json_expect(parser, ',', "expected comma"))
                return false;
        }
    }
    return json_expect(parser, '}', "expected closing brace");
}

static bool json_parse_button_state_images(json_parser_t *parser, uint16_t index)
{
    return json_parse_state_images(parser, parser->layout->nodes[index].state_images);
}

static bool json_parse_node(json_parser_t *parser, uint16_t index)
{
    ui_layout_node_t *node = &parser->layout->nodes[index];
    bool has_id = false;
    bool has_type = false;
    bool has_parent = false;
    bool saw_text = false;
    bool saw_font = false;
    bool saw_src = false;
    bool saw_range = false;
    bool saw_value = false;
    bool saw_mode = false;
    bool saw_direction = false;
    bool saw_grid_shape = false;
    char mode_name[24] = "";
    bool saw_event = false;
    bool saw_events = false;
    bool saw_events_object = false;
    bool saw_state_images = false;

    while (!json_peek(parser, '}')) {
        char key[64];
        if (!json_parse_string_buf(parser, key, sizeof(key))) {
            return false;
        }
        if (!json_expect(parser, ':', "expected colon")) {
            return false;
        }
        if (strcmp(key, "id") == 0) {
            node->id = json_parse_string(parser);
            has_id = node->id != NULL;
        } else if (strcmp(key, "type") == 0) {
            if (!json_parse_type(parser, &node->type)) {
                return false;
            }
            has_type = true;
        } else if (strcmp(key, "parent") == 0) {
            const char *parent_id = json_parse_string(parser);
            int parent_index;
            if (parent_id == NULL) {
                return false;
            }
            parent_index = json_find_node_by_id(parser->layout, parent_id);
            if (parent_index < 0) {
                json_error(parser, "parent must appear before child");
                return false;
            }
            node->parent = (uint16_t)parent_index;
            has_parent = true;
        } else if (strcmp(key, "x") == 0) {
            if (!json_parse_i16(parser, &node->x, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_X;
        } else if (strcmp(key, "y") == 0) {
            if (!json_parse_i16(parser, &node->y, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_Y;
        } else if (strcmp(key, "w") == 0) {
            if (!json_parse_i16(parser, &node->w, 0, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_W;
        } else if (strcmp(key, "h") == 0) {
            if (!json_parse_i16(parser, &node->h, 0, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_H;
        } else if (strcmp(key, "bg_color") == 0) {
            if (!json_parse_color(parser, &node->bg_color))
                return false;
            node->props |= UI_LAYOUT_PROP_BG_COLOR;
        } else if (strcmp(key, "text_color") == 0) {
            if (!json_parse_color(parser, &node->text_color))
                return false;
            node->props |= UI_LAYOUT_PROP_TEXT_COLOR;
        } else if (strcmp(key, "border_color") == 0) {
            if (!json_parse_color(parser, &node->border_color))
                return false;
            node->props |= UI_LAYOUT_PROP_BORDER_COLOR;
        } else if (strcmp(key, "indicator_color") == 0) {
            if (!json_parse_color(parser, &node->indicator_color))
                return false;
            node->props |= UI_LAYOUT_PROP_INDICATOR_COLOR;
        } else if (strcmp(key, "knob_color") == 0) {
            if (!json_parse_color(parser, &node->knob_color))
                return false;
            node->control_props |= UI_LAYOUT_CONTROL_KNOB_COLOR;
        } else if (strcmp(key, "knob_opa") == 0) {
            if (!json_parse_u8(parser, &node->knob_opa, 0, 255))
                return false;
            node->control_props |= UI_LAYOUT_CONTROL_KNOB_OPA;
        } else if (strcmp(key, "knob_border_color") == 0) {
            if (!json_parse_color(parser, &node->knob_border_color))
                return false;
            node->control_props |= UI_LAYOUT_CONTROL_KNOB_BORDER_COLOR;
        } else if (strcmp(key, "knob_border_width") == 0) {
            if (!json_parse_u8(parser, &node->knob_border_width, 0, 255))
                return false;
            node->control_props |= UI_LAYOUT_CONTROL_KNOB_BORDER_WIDTH;
        } else if (strcmp(key, "knob_radius") == 0) {
            if (json_peek(parser, '"')) {
                const char *radius = json_parse_string(parser);
                if (radius == NULL || strcmp(radius, "circle") != 0) {
                    return false;
                }
                node->knob_radius = LV_RADIUS_CIRCLE;
            } else if (!json_parse_i16(parser, &node->knob_radius, 0, 32767)) {
                return false;
            }
            node->control_props |= UI_LAYOUT_CONTROL_KNOB_RADIUS;
        } else if (strcmp(key, "knob_pad") == 0) {
            if (!json_parse_u8(parser, &node->knob_pad, 0, 255))
                return false;
            node->control_props |= UI_LAYOUT_CONTROL_KNOB_PAD;
        } else if (strcmp(key, "ext_click_area") == 0) {
            if (!json_parse_u8(parser, &node->ext_click_area, 0, 64))
                return false;
            node->control_props |= UI_LAYOUT_CONTROL_EXT_CLICK_AREA;
        } else if (strcmp(key, "selected_text_color") == 0) {
            if (!json_parse_color(parser, &node->selected_text_color))
                return false;
            node->props |= UI_LAYOUT_PROP_SELECTED_TEXT_COLOR;
        } else if (strcmp(key, "idle_text_color") == 0) {
            if (!json_parse_color(parser, &node->idle_text_color))
                return false;
            node->props |= UI_LAYOUT_PROP_IDLE_TEXT_COLOR;
        } else if (strcmp(key, "bg_opa") == 0) {
            if (!json_parse_u8(parser, &node->bg_opa, 0, 255))
                return false;
            node->props |= UI_LAYOUT_PROP_BG_OPA;
        } else if (strcmp(key, "text_opa") == 0) {
            if (!json_parse_u8(parser, &node->text_opa, 0, 255))
                return false;
            node->props |= UI_LAYOUT_PROP_TEXT_OPA;
        } else if (strcmp(key, "radius") == 0) {
            if (!json_parse_u8(parser, &node->radius, 0, 255))
                return false;
            node->props |= UI_LAYOUT_PROP_RADIUS;
        } else if (strcmp(key, "border_width") == 0) {
            if (!json_parse_u8(parser, &node->border_width, 0, 255))
                return false;
            node->props |= UI_LAYOUT_PROP_BORDER_WIDTH;
        } else if (strcmp(key, "border_opa") == 0) {
            if (!json_parse_u8(parser, &node->border_opa, 0, 255))
                return false;
            node->props |= UI_LAYOUT_PROP_BORDER_OPA;
        } else if (strcmp(key, "border_side") == 0) {
            if (!json_parse_border_side(parser, &node->border_side))
                return false;
            node->props |= UI_LAYOUT_PROP_BORDER_SIDE;
        } else if (strcmp(key, "pad_left") == 0) {
            if (!json_parse_i16(parser, &node->pad_left, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_PAD_LEFT;
        } else if (strcmp(key, "pad_top") == 0) {
            if (!json_parse_i16(parser, &node->pad_top, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_PAD_TOP;
        } else if (strcmp(key, "pad_right") == 0) {
            if (!json_parse_i16(parser, &node->pad_right, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_PAD_RIGHT;
        } else if (strcmp(key, "pad_bottom") == 0) {
            if (!json_parse_i16(parser, &node->pad_bottom, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_PAD_BOTTOM;
        } else if (strcmp(key, "text_align") == 0) {
            if (!json_parse_text_align(parser, &node->text_align))
                return false;
            node->props |= UI_LAYOUT_PROP_TEXT_ALIGN;
        } else if (strcmp(key, "text_vertical_align") == 0) {
            if (!json_parse_text_vertical_align(parser, &node->text_vertical_align))
                return false;
            node->props |= UI_LAYOUT_PROP_TEXT_VERTICAL_ALIGN;
        } else if (strcmp(key, "long_mode") == 0) {
            if (!json_parse_long_mode(parser, &node->long_mode))
                return false;
        } else if (strcmp(key, "scrollbar_mode") == 0) {
            if (!json_parse_scrollbar_mode(parser, &node->scrollbar_mode))
                return false;
        } else if (strcmp(key, "text") == 0) {
            node->text = json_parse_string(parser);
            saw_text = node->text != NULL;
        } else if (strcmp(key, "font") == 0) {
            node->font = json_parse_string(parser);
            saw_font = node->font != NULL;
        } else if (strcmp(key, "src") == 0) {
            node->src = json_parse_string(parser);
            saw_src = node->src != NULL;
        } else if (strcmp(key, "bind") == 0) {
            node->bind = json_parse_string(parser);
        } else if (strcmp(key, "action") == 0) {
            if (saw_events_object) {
                json_error(parser, "action cannot be combined with events object");
                return false;
            }
            node->action = json_parse_string(parser);
        } else if (strcmp(key, "event") == 0) {
            if (saw_event || saw_events) {
                json_error(parser, "use only one of event/events");
                return false;
            }
            if (!json_parse_event_name(parser, &node->events)) {
                return false;
            }
            saw_event = true;
        } else if (strcmp(key, "events") == 0) {
            if (saw_event || saw_events) {
                json_error(parser, "use only one of event/events");
                return false;
            }
            if (json_peek(parser, '{')) {
                if (node->action != NULL && node->action[0] != '\0') {
                    json_error(parser, "action cannot be combined with events object");
                    return false;
                }
                if (!json_parse_event_action_map(parser, index, &node->events)) {
                    return false;
                }
                saw_events_object = true;
            } else if (!json_parse_event_list(parser, &node->events)) {
                return false;
            }
            saw_events = true;
        } else if (strcmp(key, "hidden") == 0) {
            bool value;
            if (!json_parse_bool(parser, &value))
                return false;
            node->hidden = value ? 1u : 0u;
            node->props |= UI_LAYOUT_PROP_HIDDEN;
        } else if (strcmp(key, "clickable") == 0) {
            bool value;
            if (!json_parse_bool(parser, &value))
                return false;
            node->clickable = value ? 1 : 0;
            node->props |= UI_LAYOUT_PROP_CLICKABLE;
        } else if (strcmp(key, "scrollable") == 0) {
            bool value;
            if (!json_parse_bool(parser, &value))
                return false;
            node->scrollable = value ? 1 : 0;
            node->props |= UI_LAYOUT_PROP_SCROLLABLE;
        } else if (strcmp(key, "reset_style") == 0) {
            bool value;
            if (!json_parse_bool(parser, &value))
                return false;
            node->reset_style = value ? 1u : 0u;
            node->props |= UI_LAYOUT_PROP_RESET_STYLE;
        } else if (strcmp(key, "pivot") == 0) {
            if (!json_parse_pair(parser, &node->pivot_x, &node->pivot_y, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_PIVOT;
        } else if (strcmp(key, "offset") == 0) {
            if (!json_parse_pair(parser, &node->offset_x, &node->offset_y, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_OFFSET_X | UI_LAYOUT_PROP_OFFSET_Y;
        } else if (strcmp(key, "offset_x") == 0) {
            if (!json_parse_i16(parser, &node->offset_x, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_OFFSET_X;
        } else if (strcmp(key, "offset_y") == 0) {
            if (!json_parse_i16(parser, &node->offset_y, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_OFFSET_Y;
        } else if (strcmp(key, "rotation") == 0) {
            if (!json_parse_i16(parser, &node->rotation, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_ROTATION;
        } else if (strcmp(key, "range") == 0) {
            int16_t min;
            int16_t max;
            if (!json_parse_pair(parser, &min, &max, -32768, 32767))
                return false;
            if (min > max) {
                json_error(parser, "bar range min > max");
                return false;
            }
            node->bar_min = min;
            node->bar_max = max;
            node->props |= UI_LAYOUT_PROP_BAR_RANGE;
            saw_range = true;
        } else if (strcmp(key, "value") == 0) {
            if (!json_parse_i16(parser, &node->bar_value, -32768, 32767))
                return false;
            node->props |= UI_LAYOUT_PROP_BAR_VALUE;
            saw_value = true;
        } else if (strcmp(key, "mode") == 0) {
            if (!json_parse_string_buf(parser, mode_name, sizeof(mode_name)))
                return false;
            saw_mode = true;
        } else if (strcmp(key, "direction") == 0) {
            static const char *const names[] = {"horizontal", "vertical"};
            static const int32_t values[] = {0, 1};
            int32_t value;
            if (!json_parse_enum_string(parser, names, values, 2u, &value))
                return false;
            node->direction = (uint8_t)value;
            saw_direction = true;
        } else if (strcmp(key, "rows") == 0 || strcmp(key, "columns") == 0 ||
                   strcmp(key, "row_gap") == 0 || strcmp(key, "column_gap") == 0) {
            bool shape = strcmp(key, "rows") == 0 || strcmp(key, "columns") == 0;
            int16_t value;
            if (!json_parse_i16(parser, &value, shape ? 1 : 0, shape ? UI_LAYOUT_MAX_NODES : 32767))
                return false;
            if (strcmp(key, "rows") == 0)
                node->rows = (uint16_t)value;
            else if (strcmp(key, "columns") == 0)
                node->columns = (uint16_t)value;
            else if (strcmp(key, "row_gap") == 0)
                node->row_gap = (uint16_t)value;
            else
                node->column_gap = (uint16_t)value;
            saw_grid_shape = saw_grid_shape || shape;
        } else if (strcmp(key, "animation") == 0) {
            if (!json_skip_value(parser))
                return false;
        } else if (strcmp(key, "themes") == 0) {
            if (!json_parse_themes(parser, index))
                return false;
        } else if (strcmp(key, "state_images") == 0) {
            if (saw_state_images) {
                json_error(parser, "duplicate state_images property");
                return false;
            }
            saw_state_images = true;
            if (!json_parse_button_state_images(parser, index))
                return false;
        } else {
            json_error(parser, "unknown node property");
            return false;
        }
        if (parser->layout->error[0] != '\0') {
            return false;
        }
        if (!json_peek(parser, '}')) {
            if (!json_expect(parser, ',', "expected comma")) {
                return false;
            }
        }
    }
    if (!json_expect(parser, '}', "expected closing brace")) {
        return false;
    }
    if (!has_id || !has_type) {
        json_error(parser, "node requires id and type");
        return false;
    }
    if (node->type == UI_LAYOUT_TYPE_SCREEN) {
        if (has_parent) {
            json_error(parser, "screen must not have parent");
            return false;
        }
        node->parent = 0xffffu;
    } else if (!has_parent) {
        json_error(parser, "non-screen node requires parent");
        return false;
    }
    if (node->type == UI_LAYOUT_TYPE_SLIDER) {
        if (!saw_range) {
            node->bar_min = 0;
            node->bar_max = 100;
            node->props |= UI_LAYOUT_PROP_BAR_RANGE;
        }
        if (!saw_value)
            node->props |= UI_LAYOUT_PROP_BAR_VALUE;
    }
    if (node->type == UI_LAYOUT_TYPE_SCROLL_VIEW && !saw_direction)
        node->direction = 1;
    if (saw_mode) {
        if ((node->type == UI_LAYOUT_TYPE_CONTAINER || node->type == UI_LAYOUT_TYPE_SCROLL_VIEW)) {
            if (strcmp(mode_name, "absolute") == 0)
                node->container_mode = 0;
            else if (strcmp(mode_name, "grid") == 0)
                node->container_mode = 1;
            else if (strcmp(mode_name, "row") == 0)
                node->container_mode = 2;
            else if (strcmp(mode_name, "column") == 0)
                node->container_mode = 3;
            else {
                json_error(parser, "invalid container mode");
                return false;
            }
        } else if ((node->type == UI_LAYOUT_TYPE_BAR || node->type == UI_LAYOUT_TYPE_SLIDER)) {
            if (strcmp(mode_name, "normal") == 0)
                node->bar_mode = 0;
            else if (strcmp(mode_name, "symmetrical") == 0)
                node->bar_mode = 1;
            else if (strcmp(mode_name, "range") == 0)
                node->bar_mode = 2;
            else {
                json_error(parser, "invalid bar mode");
                return false;
            }
        } else {
            json_error(parser, "mode requires container/bar");
            return false;
        }
    }
    if ((saw_direction && node->type != UI_LAYOUT_TYPE_PAGER &&
         node->type != UI_LAYOUT_TYPE_SCROLL_VIEW) ||
        (saw_grid_shape &&
         ((node->type != UI_LAYOUT_TYPE_CONTAINER && node->type != UI_LAYOUT_TYPE_SCROLL_VIEW) ||
          node->container_mode != 1))) {
        json_error(parser, "invalid arrangement fields");
        return false;
    }
    if ((node->type == UI_LAYOUT_TYPE_BAR || node->type == UI_LAYOUT_TYPE_SLIDER)) {
        if (node->type == UI_LAYOUT_TYPE_BAR && (!saw_range || !saw_value)) {
            json_error(parser, "bar requires range and value");
            return false;
        }
    } else if (saw_range || saw_value) {
        json_error(parser, "bar fields on non-bar node");
        return false;
    }
    if (node->type != UI_LAYOUT_TYPE_IMAGE && node->type != UI_LAYOUT_TYPE_BUTTON &&
        node->type != UI_LAYOUT_TYPE_LIST && node->type != UI_LAYOUT_TYPE_LIST_ITEM && saw_src) {
        json_error(parser, "src on unsupported node");
        return false;
    }
    if (node->type != UI_LAYOUT_TYPE_LABEL && node->type != UI_LAYOUT_TYPE_BUTTON &&
        node->type != UI_LAYOUT_TYPE_LIST_ITEM && (saw_text || saw_font)) {
        json_error(parser, "text/font fields on unsupported node");
        return false;
    }
    if (node->type != UI_LAYOUT_TYPE_BUTTON && saw_state_images) {
        json_error(parser, "state_images on non-button node");
        return false;
    }
    if ((saw_event || (saw_events && !saw_events_object)) &&
        (node->action == NULL || node->action[0] == '\0')) {
        json_error(parser, "event/events requires action");
        return false;
    }
    return true;
}

static bool json_parse_root(json_parser_t *parser)
{
    bool has_nodes = false;
    bool has_schema = false;
    bool has_version = false;
    if (!json_expect(parser, '{', "expected root object")) {
        return false;
    }
    while (!json_peek(parser, '}')) {
        char key[64];
        if (!json_parse_string_buf(parser, key, sizeof(key))) {
            return false;
        }
        if (!json_expect(parser, ':', "expected colon")) {
            return false;
        }
        if (strcmp(key, "schema") == 0) {
            char schema[64];
            if (!json_parse_string_buf(parser, schema, sizeof(schema)))
                return false;
            if (strcmp(schema, UI_LAYOUT_SCHEMA_NAME) != 0) {
                json_error(parser, "unsupported schema");
                return false;
            }
            has_schema = true;
        } else if (strcmp(key, "version") == 0) {
            int32_t version;
            if (!json_parse_int32(parser, &version) ||
                version != (int32_t)UI_LAYOUT_SCHEMA_VERSION) {
                json_error(parser, "unsupported schema version");
                return false;
            }
            has_version = true;
        } else if (strcmp(key, "page") == 0 || strcmp(key, "ui_code") == 0) {
            char ignored[128];
            if (!json_parse_string_buf(parser, ignored, sizeof(ignored)))
                return false;
        } else if (strcmp(key, "canvas") == 0) {
            if (!json_expect(parser, '{', "expected canvas object"))
                return false;
            while (!json_peek(parser, '}')) {
                char canvas_key[32];
                int32_t value;
                if (!json_parse_string_buf(parser, canvas_key, sizeof(canvas_key)))
                    return false;
                if (!json_expect(parser, ':', "expected colon"))
                    return false;
                if (!json_parse_int32(parser, &value) || value < 1 || value > 4096) {
                    json_error(parser, "invalid canvas size");
                    return false;
                }
                if (!json_peek(parser, '}') && !json_expect(parser, ',', "expected comma"))
                    return false;
            }
            if (!json_expect(parser, '}', "expected closing brace"))
                return false;
        } else if (strcmp(key, "nodes") == 0) {
            if (!json_expect(parser, '[', "expected nodes array"))
                return false;
            parser->layout->node_count = 0u;
            while (!json_peek(parser, ']')) {
                if (parser->layout->node_count >= UI_LAYOUT_MAX_NODES) {
                    json_error(parser, "too many nodes");
                    return false;
                }
                if (!json_expect(parser, '{', "expected node object"))
                    return false;
                if (!json_parse_node(parser, parser->layout->node_count))
                    return false;
                parser->layout->node_count++;
                if (!json_peek(parser, ']') && !json_expect(parser, ',', "expected comma"))
                    return false;
            }
            if (!json_expect(parser, ']', "expected closing bracket"))
                return false;
            has_nodes = true;
        } else {
            json_error(parser, "unknown root property");
            return false;
        }
        if (!json_peek(parser, '}') && !json_expect(parser, ',', "expected comma")) {
            return false;
        }
    }
    if (!json_expect(parser, '}', "expected closing brace")) {
        return false;
    }
    json_skip_ws(parser);
    if (parser->p != parser->end) {
        json_error(parser, "trailing data");
        return false;
    }
    if (!has_schema || !has_version) {
        json_error(parser, "missing schema or version");
        return false;
    }
    if (!has_nodes) {
        json_error(parser, "missing nodes");
        return false;
    }
    return true;
}

ui_layout_t *ui_layout_json_load(const char *path, const ui_layout_resolver_t *resolver, char *err,
                                 size_t err_cap)
{
    unsigned char *data = NULL;
    uint32_t size = 0u;
    uint64_t parse_start;
    ui_layout_t *layout;
    json_parser_t parser;
    char local_error[224];

    if (ui_layout_read_file(path, &data, &size, err, err_cap) != 0) {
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

    parser.layout = layout;
    parser.begin = (const char *)data;
    parser.p = (const char *)data;
    parser.end = (const char *)data + size;
    parse_start = ui_layout_now_us();
    if (!json_parse_root(&parser) || !ui_layout_validate_model(layout)) {
        layout->stats.parse_us = ui_layout_now_us() - parse_start;
        (void)snprintf(local_error, sizeof(local_error), "%s", ui_layout_error(layout));
        free(data);
        ui_layout_destroy(layout);
        if (err != NULL && err_cap > 0u)
            (void)snprintf(err, err_cap, "%s", local_error);
        return NULL;
    }
    layout->stats.parse_us = ui_layout_now_us() - parse_start;
    free(data);
    return layout;
}
