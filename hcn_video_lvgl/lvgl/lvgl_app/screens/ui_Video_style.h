#ifndef UI_VIDEO_STYLE_H
#define UI_VIDEO_STYLE_H

#include "lvgl.h"

LV_FONT_DECLARE(video_font_20);
LV_FONT_DECLARE(video_font_32);

#ifdef VIDEO_FALLBACK_FONT
LV_FONT_DECLARE(VIDEO_FALLBACK_FONT);
#define VIDEO_FALLBACK_GET() (&VIDEO_FALLBACK_FONT)
#else
#include "fonts/ui_font_chinese_16.h"
#define VIDEO_FALLBACK_GET() ui_font_chinese_16_get()
#endif

#ifndef VIDEO_FALLBACK_FONT
#define VIDEO_FALLBACK_FONT ui_font_chinese_16
#endif
LV_FONT_DECLARE(VIDEO_FALLBACK_FONT);

#define V_BG        lv_color_hex(0x0F1418)
#define V_PANEL     lv_color_hex(0x17202A)
#define V_RAISED    lv_color_hex(0x1F2933)
#define V_LINE      lv_color_hex(0x2B3845)
#define V_TEXT      lv_color_hex(0xF2F5F7)
#define V_MUTED     lv_color_hex(0x8D9BA8)
#define V_ACCENT    lv_color_hex(0x7BB191)
#define V_ACCENT_BG lv_color_hex(0x25392E)

#define VF_ICON  (&lv_font_montserrat_32)
#define VF_SYM   (&lv_font_montserrat_20)

#define V_SCREEN_W 1024
#define V_SCREEN_H 600
#define V_HEADER_H 64

#endif
