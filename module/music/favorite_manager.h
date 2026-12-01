/* Copyright (C) AutoChips Inc. All rights reserved. */

#ifndef FAVORITE_MANAGER_H
#define FAVORITE_MANAGER_H

#include "hal_music_types.h"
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
