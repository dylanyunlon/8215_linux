/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * Generated from ui_resources/strings/src/*.json by ui_resources/tools/gen_strings.js.
 */

#ifndef HCN_LANG_H
#define HCN_LANG_H
#include "lvgl.h"
#include "font_list.h"
#include "string_ids.h"
#include "font_ids.h"

typedef struct {
    char *lan_name;
    int font_id;
    bool c_flag;
} hcn_language_t;

void hcn_set_language(lang_type_t lang);

const char *hcn_get_translation(key_id_t key);

const lv_font_t *hcn_init_lang_font(int font_id, int font_size);

const lv_font_t *hcn_get_lang_font(int font_id, int font_size, bool c_flag);

const lv_font_t *hcn_get_multi_lang_font(int font_size);

const lv_font_t *hcn_get_c_font(int font_id, int font_size);

const hcn_language_t *get_current_lang();

lang_type_t get_current_lang_type(void);

#endif // HCN_LANG_H
