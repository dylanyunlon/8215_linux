#ifndef UI_VIDEO_H
#define UI_VIDEO_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

extern lv_obj_t *ui_Video;

void ui_Video_screen_init(lv_obj_t **screen);
void ui_Video_screen_destroy(void);
void ui_Video_on_enter(void);
void ui_Video_on_leave(void);
void ui_Video_set_scan_root(const char *path);
void ui_Video_set_back_callback(void (*cb)(void));
void ui_Video_tick(void);
void ui_Video_frame_tick(void);
int ui_Video_missing_glyphs(const char *text);
const char *const *ui_Video_strings(int *count);

#ifdef __cplusplus
}
#endif

#endif
