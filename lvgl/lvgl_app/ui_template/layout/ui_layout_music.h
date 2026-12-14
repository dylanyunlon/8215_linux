#ifndef UI_LAYOUT_MUSIC_H
#define UI_LAYOUT_MUSIC_H
#include "ui_layout_module.h"
extern const ui_layout_page_module_t ui_layout_music_module;
/*
 * 停止本页定时刷新、注销 action 并释放封面 UI 引用；不等价于停止本地音乐播放。
 */
void ui_layout_music_stop(void);
#endif
