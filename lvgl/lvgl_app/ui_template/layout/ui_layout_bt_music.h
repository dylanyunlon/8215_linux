#ifndef UI_LAYOUT_BT_MUSIC_H
#define UI_LAYOUT_BT_MUSIC_H
#include "ui_layout_module.h"
/*
 * 蓝牙全屏页模块：订阅 ViewModel 更新 ID3/歌词/封面，页面关闭时释放订阅和 UI 资源。
 */
extern const ui_layout_page_module_t ui_layout_bt_music_module;
void ui_layout_bt_music_stop(void);
#endif
