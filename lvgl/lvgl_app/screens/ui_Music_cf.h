#ifndef UI_MUSIC_CF_H
#define UI_MUSIC_CF_H

#include <stdbool.h>
#include "lvgl/lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void music_cf_create(lv_obj_t *parent, int x, int y, int w, int h);
void music_cf_destroy(void);
void music_cf_set_visible(bool visible);
bool music_cf_is_visible(void);
void music_cf_refresh(void);
void music_cf_on_art_ready(const char *path);
float music_cf_get_position(void);

#ifdef __cplusplus
}
#endif
#endif
