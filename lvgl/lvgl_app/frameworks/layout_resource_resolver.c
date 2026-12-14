/**
 * @file layout_resource_resolver.c
 * @brief Application resource resolution for layout text, font and image tokens.
 */

#include "layout_resource_resolver.h"

#include "hcn_lang.h"
#include "hcn_ui.h"
#include "font_data.h"
#include "string_keys.h"
#include "ui_layout_page.h"
#include "hcn_page_surface.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *name;
    int key;
} string_entry_t;

static const string_entry_t s_string_keys[] = {
#define STRING_ENTRY(name) {#name, (int)(name)},
    STRING_KEYS(STRING_ENTRY)
#undef STRING_ENTRY
};

static int layout_string_lookup(const char *name)
{
    size_t i;
    size_t count = sizeof(s_string_keys) / sizeof(s_string_keys[0]);

    for (i = 0u; i < count; i++) {
        if (strcmp(s_string_keys[i].name, name) == 0) {
            return s_string_keys[i].key;
        }
    }
    return -1;
}

static const char *layout_resolve_text(void *user, const char *token)
{
    int key;

    (void)user;
    if (token == NULL) {
        return NULL;
    }
    if (strncmp(token, "@string/", 8u) != 0) {
        return token;
    }
    key = layout_string_lookup(token + 8u);
    if (key < 0) {
        return NULL;
    }
    return hcn_get_translation((key_id_t)key);
}

static const lv_font_t *layout_resolve_font(void *user, const char *token)
{
    const char *kind;
    const char *slash;
    const hcn_font_token_t *font_token;
    const hcn_font_desc_t *desc;
    int size;
    char kind_buf[32];

    (void)user;
    if (token == NULL || strncmp(token, "@font/", 6u) != 0) {
        return NULL;
    }
    kind = token + 6u;
    slash = strchr(kind, '/');
    if (slash == NULL) {
        return NULL;
    }
    if ((size_t)(slash - kind) >= sizeof(kind_buf)) {
        return NULL;
    }
    memcpy(kind_buf, kind, (size_t)(slash - kind));
    kind_buf[slash - kind] = '\0';
    size = atoi(slash + 1);
    if (size <= 0) {
        return NULL;
    }

    font_token = hcn_font_token(kind_buf);
    if (font_token == NULL) {
        return NULL;
    }
    desc = hcn_font_desc(font_token->family_id);
    if (desc == NULL) {
        return NULL;
    }
    return hcn_get_lang_font(desc->id, size, desc->mode == HCN_FONT_MODE_BITMAP);
}

static const char *layout_resolve_image(void *user, const char *token, char *buf, size_t cap)
{
    const char *rel;

    (void)user;
    if (token == NULL) {
        return NULL;
    }
    if (strncmp(token, "@img/", 5u) != 0) {
        return token;
    }
    rel = token + 5u;
    (void)snprintf(buf, cap, "%s/image/%s", ui_asset_root(), rel);
    return buf;
}

static const ui_layout_resolver_t s_resolver = {NULL, layout_resolve_text, layout_resolve_font,
                                                layout_resolve_image};

const ui_layout_resolver_t *hcn_layout_resource_resolver(void)
{
    return &s_resolver;
}

static const char *layout_asset_root(void *user)
{
    (void)user;
    return ui_asset_native_root();
}

static lv_obj_t *layout_root_parent(void *user)
{
    (void)user;
    return hcn_page_surface_content_parent();
}

void hcn_layout_resource_resolver_register(void)
{
    ui_layout_set_root_parent_provider(layout_root_parent, NULL);
    ui_layout_page_set_default_resolver(&s_resolver);
    ui_layout_page_set_asset_root_provider(layout_asset_root, NULL);
}
