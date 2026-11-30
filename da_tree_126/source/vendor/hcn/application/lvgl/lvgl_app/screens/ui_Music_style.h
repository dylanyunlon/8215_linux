#ifndef UI_MUSIC_STYLE_H
#define UI_MUSIC_STYLE_H

#include "lvgl/lvgl.h"

LV_FONT_DECLARE(music_font_20);
LV_FONT_DECLARE(music_font_32);

#define C_BG        lv_color_hex(0x0F1418)
#define C_PANEL     lv_color_hex(0x17202A)
#define C_RAISED    lv_color_hex(0x1F2933)
#define C_LINE      lv_color_hex(0x2B3845)
#define C_TEXT      lv_color_hex(0xF2F5F7)
#define C_MUTED     lv_color_hex(0x8D9BA8)
#define C_ACCENT    lv_color_hex(0x7BB191)
#define C_ACCENT_BG lv_color_hex(0x25392E)

#ifndef MUSIC_UI_BACKDROP
#define MUSIC_UI_BACKDROP 0
#endif

#define F_BODY   (&music_font_20)
#define F_TITLE  (&music_font_32)
#define F_ICON   (&lv_font_montserrat_32)
#define F_SYM    (&lv_font_montserrat_20)

#endif
