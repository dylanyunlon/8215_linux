#ifndef UI_MUSIC_H
#define UI_MUSIC_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lvgl/lvgl.h"
#include "hcn_music_mw.h"

extern lv_obj_t *ui_Music;

void ui_Music_screen_init(lv_obj_t **screen);
void ui_Music_screen_destroy(void);

void ui_Music_refresh(void);

void ui_Music_on_event(hcn_music_mw_event_t event, int32_t arg);

#ifdef __cplusplus
}
#endif
#endif
