/**
 * @file favorite_manager.h
 * @brief Music favorite (collection) list manager.
 *
 * C implementation of Android AutoMediaPlayer's FavoriteManager.java.
 *
 * Features:
 *   - Add/remove/query favorites by filepath
 *   - Persist to a simple text DB file
 *   - Max capacity limit (128, matching Android MAX_FAVORITE_INFO_THRESHOLD)
 *   - Event callback for UI refresh
 *
 * Thread safety: All public functions are thread-safe (internal mutex).
 *
 * File location: source/packages/application/musicplayer/awtk_app/src/favorite_manager.h
 *
 * Copyright (C) AutoChips Inc. All rights reserved.
 */

#ifndef FAVORITE_MANAGER_H
#define FAVORITE_MANAGER_H

#include "music_scanner.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FAVORITE_SOFT_LIMIT  128

#define FAVORITE_DB_PATH    "/data/music/favorites.db"

typedef enum {
    FAVORITE_OP_INITED    = 0,
    FAVORITE_OP_ADD       = 1,
    FAVORITE_OP_REMOVE    = 2,
    FAVORITE_OP_UPDATE    = 3,
    FAVORITE_OP_MAX_LIMIT = 4,
} favorite_op_t;

typedef void (*favorite_callback_t)(favorite_op_t op,
                                    const MusicInfo* info,
                                    int index);

int favorite_init(favorite_callback_t cb);

void favorite_deinit(void);

bool favorite_add(const MusicInfo* info);

bool favorite_remove(const char* filepath);

bool favorite_contains(const char* filepath);

bool favorite_toggle(const MusicInfo* info);

const MusicInfo* favorite_get_list(int* out_count);

void favorite_save(void);

int favorite_validate(const MusicList* music_list);

#ifdef __cplusplus
}
#endif

#endif
