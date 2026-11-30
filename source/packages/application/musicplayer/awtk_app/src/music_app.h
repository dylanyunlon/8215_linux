/**
 * @file music_app.h
 * @brief AWTK Music Player Application Controller.
 *
 * Integrates all sub-modules into one cohesive application:
 *   - usb_monitor:   USB/SD hotplug detection
 *   - music_scanner: File scanning + ID3 parsing
 *   - music_player:  Playback engine (libatcmediaplayer)
 *   - AWTK UI:       GUI widgets + data binding
 *
 * Architecture (matches Android LocalService / MediaService pattern):
 *
 *   ┌─────────────────────────────────────────────────────┐
 *   │  AWTK UI (widgets, event handlers)                   │
 *   │    ↕ music_app_xxx() API                             │
 *   ├─────────────────────────────────────────────────────┤
 *   │  music_app (this module) — coordinator               │
 *   │    ├─ usb_monitor  (Linux uevent netlink)           │
 *   │    ├─ music_scanner (dir scan + ID3v2 parse)        │
 *   │    ├─ music_player  (libatcmediaplayer wrapper)     │
 *   │    └─ storage_device[] (per-device state)           │
 *   └─────────────────────────────────────────────────────┘
 *
 * Reference: Android AutoMediaPlayer/app/.../local/LocalService.java
 *
 * Copyright (C) AutoChips Inc. All rights reserved.
 */

#ifndef MUSIC_APP_H
#define MUSIC_APP_H

#ifdef AWTK_STUB
#include "awtk_stub.h"
#else
#include "awtk.h"
#endif

#include "music_scanner.h"
#include "music_player.h"
#include "usb_monitor.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_STORAGE_DEVICES  4

typedef struct {
    bool            mounted;
    bool            scanning;
    bool            scan_done;
    bool            id3_done;
    storage_type_t  type;
    char            mount_point[STORAGE_PATH_MAX];
    char            volume_uuid[64];
    MusicList*      music_list;
    volatile int    scan_generation;
} storage_device_state_t;

typedef enum {
    PLAYLIST_TYPE_DEVICE   = 0,
    PLAYLIST_TYPE_FOLDER   = 1,
    PLAYLIST_TYPE_FAVORITE = 2,
    PLAYLIST_TYPE_ALBUM    = 3,
    PLAYLIST_TYPE_ARTIST   = 4,
} playlist_type_t;

typedef struct {
    int                     current_device_idx;

    PlayMode                play_mode;

    playlist_type_t         playlist_type;

    const MusicInfo*        current_info;
    int                     current_position_ms;
    int                     current_duration_ms;

    PlayerState             player_state;

    char                    last_path[MUSIC_MAX_PATH_LEN];
    int                     last_position_ms;
} music_app_state_t;

typedef enum {
    APP_EVENT_STORAGE_MOUNTED       = 1,
    APP_EVENT_STORAGE_UNMOUNTED     = 2,
    APP_EVENT_SCAN_STARTED          = 3,
    APP_EVENT_SCAN_FINISHED         = 4,
    APP_EVENT_TRACK_CHANGED         = 5,
    APP_EVENT_STATE_CHANGED         = 6,
    APP_EVENT_POSITION_CHANGED      = 7,
    APP_EVENT_PLAYLIST_CHANGED      = 8,
    APP_EVENT_ERROR                 = 9,
    APP_EVENT_FAVORITE_CHANGED      = 10,
    APP_EVENT_SCAN_PROGRESS         = 11,
} music_app_event_t;

typedef void (*music_app_ui_callback_t)(music_app_event_t event,
                                        void* param);


int music_app_init(music_app_ui_callback_t ui_cb);

void music_app_deinit(void);

const music_app_state_t* music_app_get_state(void);

void music_app_play(int index);
void music_app_pause(void);
void music_app_resume(void);
void music_app_stop(void);
void music_app_next(void);
void music_app_prev(void);
void music_app_seek(int position_ms);
void music_app_toggle_play_pause(void);

#define MUSIC_APP_SEEK_STEP_MS  5000
void music_app_seek_forward(int step_ms);
void music_app_seek_backward(int step_ms);

void music_app_set_play_mode(PlayMode mode);
void music_app_cycle_play_mode(void);

int              music_app_get_playlist_count(void);
const MusicInfo* music_app_get_track_info(int index);
int              music_app_get_current_index(void);

int  music_app_get_device_count(void);
const storage_device_state_t* music_app_get_device(int idx);
void music_app_switch_device(int idx);

bool music_app_is_player_locked(void);

int music_app_safe_play(int index);
int music_app_safe_next(void);
int music_app_safe_prev(void);

void music_app_rescan(void);

void music_app_save_state(void);
void music_app_restore_state(void);

bool music_app_toggle_favorite(void);
bool music_app_is_favorite(void);
int  music_app_get_favorite_count(void);
const MusicInfo* music_app_get_favorite_list(int* out_count);


void music_app_get_folder_list(const char*** out_folders, int* out_count);

void music_app_play_folder(const char* folder_path);


int music_app_search(const char* keyword, const MusicInfo** results, int max_results);


#include "darray.h"

DARRAY_DEFINE(MusicPtrArray, const MusicInfo*)

typedef struct {
    char            key[MUSIC_MAX_TAG_LEN];
    MusicPtrArray   items;
} music_group_t;

DARRAY_DEFINE(GroupArray, music_group_t)

DARRAY_DEFINE(StrPtrArray, char*)

void music_app_get_album_list(const music_group_t** out_groups, int* out_count);

void music_app_get_artist_list(const music_group_t** out_groups, int* out_count);

void music_app_play_group(const music_group_t* group, int index);


typedef struct {
    int  time_ms;
    char text[256];
} lrc_line_t;

typedef struct {
    lrc_line_t* lines;
    int         count;
    int         capacity;
} lrc_data_t;

const lrc_data_t* music_app_get_lyrics(void);

int music_app_get_lyrics_line(int time_ms);


int music_app_get_album_art(const uint8_t** out_data, int* out_size);

int music_app_extract_art(const char* filepath, uint8_t** out_data, int* out_size);


void music_app_on_acc_off(void);

void music_app_on_acc_on(void);


void music_app_restore_full_playlist(void);

#ifdef __cplusplus
}
#endif

#endif