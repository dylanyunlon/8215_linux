#ifndef MUSIC_FOCUS_H
#define MUSIC_FOCUS_H

#include "hcn_music_mw.h"

#ifdef __cplusplus
extern "C" {
#endif

int  music_focus_init(void);
void music_focus_deinit(void);
void music_focus_on_event(hcn_music_mw_event_t event, int32_t arg);

#ifdef __cplusplus
}
#endif
#endif
