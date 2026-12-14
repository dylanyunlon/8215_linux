#ifndef UI_LAYOUT_RADIO_H
#define UI_LAYOUT_RADIO_H
#include "ui_layout_module.h"
#include "ui_layout.h"
extern const ui_layout_page_module_t ui_layout_radio_module;
bool ui_layout_radio_active(void);
void ui_layout_radio_stop(void);
lv_obj_t *ui_layout_radio_widget(const char *member, ui_layout_type_t type);
/*
 * freqs 以 kHz 表示频率，最多复制页面可容纳的 18 个预置项；不负责持久化到服务。
 */
void ui_layout_radio_presets(const int *freqs, int count);
void ui_layout_radio_highlight(int index);
#endif
