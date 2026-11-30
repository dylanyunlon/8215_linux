/**
 * @file music_ui.h
 * @brief AWTK UI layer for the music player.
 *
 * Creates and manages all AWTK widgets:
 *   - Song title / artist / album labels
 *   - Play/pause/prev/next buttons
 *   - Progress slider
 *   - Playlist list_view
 *   - Play mode indicator
 *   - Storage device status
 *   - Scanning progress indicator
 *
 * Reference: Android AutoMediaPlayer MusicInfoLayout / MusicListLayout
 *
 * Copyright (C) AutoChips Inc. All rights reserved.
 */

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
