#ifndef MUSIC_FOCUS_H
#define MUSIC_FOCUS_H

#include "music_app.h"

#ifdef __cplusplus
extern "C" {
#endif

int  music_focus_init(void);
void music_focus_deinit(void);
void music_focus_on_app_event(music_app_event_t event, void *param);

#ifdef __cplusplus
}
#endif
#endif
