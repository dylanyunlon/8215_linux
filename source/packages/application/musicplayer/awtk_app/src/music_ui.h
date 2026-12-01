/* Copyright (C) AutoChips Inc. All rights reserved. */

#ifndef MUSIC_UI_H
#define MUSIC_UI_H

#include "awtk.h"
#include "music_app.h"

#ifdef __cplusplus
extern "C" {
#endif

ret_t music_ui_create(widget_t* win);

void music_ui_destroy(void);

void music_ui_on_app_event(music_app_event_t event, void* param);

#ifdef __cplusplus
}
#endif

#endif
