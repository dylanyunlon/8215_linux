#ifndef UI_LAYOUT_SETTING_SUBPAGES_H
#define UI_LAYOUT_SETTING_SUBPAGES_H

#include "ui_layout_page.h"

/*
 * UI 线程内部导航入口，owner 必须在子页存活期间有效。
 * 密码/NFC 等业务动作当前以 UI 响应为主，不把占位面板视作真实硬件功能完成。
 */
bool ui_layout_setting_subpage_open(ui_layout_page_t *owner, const char *action);
void ui_layout_setting_subpages_close(void);
void ui_layout_setting_subpages_reset(void);

#endif
