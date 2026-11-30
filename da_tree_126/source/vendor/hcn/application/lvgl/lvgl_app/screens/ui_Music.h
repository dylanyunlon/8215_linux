#ifndef UI_MUSIC_H
#define UI_MUSIC_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lvgl/lvgl.h"
#include "music_app.h"

extern lv_obj_t *ui_Music;

void ui_Music_screen_init(lv_obj_t **screen);
void ui_Music_screen_destroy(void);

void ui_Music_refresh(void);

void ui_Music_on_app_event(music_app_event_t event, void *param);

#ifdef __cplusplus
}
#endif
#endif
