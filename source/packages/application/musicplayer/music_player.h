#ifndef MUSIC_PLAYER_H
#define MUSIC_PLAYER_H

#include "music_scanner.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int   uid;
    char  filepath[MUSIC_MAX_PATH_LEN];
} TrackRef;

typedef enum {
    PLAY_MODE_SEQUENTIAL = 0,
    PLAY_MODE_REPEAT_ALL = 1,
    PLAY_MODE_REPEAT_ONE = 2,
    PLAY_MODE_SHUFFLE    = 3,
} PlayMode;

typedef enum {
    PLAYER_STATE_IDLE           = 0,
    PLAYER_STATE_PLAYING        = 1,
    PLAYER_STATE_PAUSED         = 2,
    PLAYER_STATE_STOPPED        = 3,
    PLAYER_STATE_TRACK_FINISHED = 4,
    PLAYER_STATE_ERROR   = 4,
} PlayerState;

typedef void (*on_state_changed_fn)(PlayerState state, void *user_data);
typedef void (*on_track_changed_fn)(int index, const MusicInfo *info, void *user_data);
typedef void (*on_position_changed_fn)(int position_ms, int duration_ms, void *user_data);

typedef struct MusicPlayerContext MusicPlayerContext;

MusicPlayerContext *music_player_create(void);

void music_player_destroy(MusicPlayerContext *ctx);

int music_player_set_playlist_refs(MusicPlayerContext *ctx,
                                   const TrackRef *refs, int count);

int music_player_set_playlist(MusicPlayerContext *ctx, const MusicList *list);

int music_player_get_playlist_count(MusicPlayerContext *ctx);

const TrackRef *music_player_get_track_ref(MusicPlayerContext *ctx, int index);

const MusicInfo *music_player_get_track_info(MusicPlayerContext *ctx, int index);

int music_player_get_current_index(MusicPlayerContext *ctx);

int music_player_play(MusicPlayerContext *ctx, int index);

int music_player_pause(MusicPlayerContext *ctx);

int music_player_resume(MusicPlayerContext *ctx);

int music_player_stop(MusicPlayerContext *ctx);

int music_player_next(MusicPlayerContext *ctx);

int music_player_prev(MusicPlayerContext *ctx);

int music_player_seek(MusicPlayerContext *ctx, int position_ms);

void music_player_set_mode(MusicPlayerContext *ctx, PlayMode mode);

PlayMode music_player_get_mode(MusicPlayerContext *ctx);

PlayerState music_player_get_state(MusicPlayerContext *ctx);

int music_player_get_position(MusicPlayerContext *ctx);

void music_player_set_state_callback(MusicPlayerContext *ctx,
                                     on_state_changed_fn cb, void *user_data);

void music_player_set_track_callback(MusicPlayerContext *ctx,
                                     on_track_changed_fn cb, void *user_data);

void music_player_set_position_callback(MusicPlayerContext *ctx,
                                        on_position_changed_fn cb, void *user_data);

#ifdef __cplusplus
}
#endif

#endif
