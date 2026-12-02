#include "dev_config.h"

#if MW_MUSIC_ENABLE

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "hal_music.h"
#include "hal_music_engine.h"

#define HAL_MUSIC_ENGINE_LIB "libmusicplayer.so"

#define HAL_MUSIC_ENGINE_FUNCS(X) \
    X(music_list_append) \
    X(music_list_create) \
    X(music_list_destroy) \
    X(music_list_swap_contents) \
    X(music_scan_directory_cancellable) \
    X(music_scan_set_cache) \
    X(music_db_load) \
    X(music_db_save) \
    X(music_parse_id3v2) \
    X(music_player_create) \
    X(music_player_destroy) \
    X(music_player_get_current_index) \
    X(music_player_get_playlist_count) \
    X(music_player_get_state) \
    X(music_player_get_track_ref) \
    X(music_player_next) \
    X(music_player_pause) \
    X(music_player_play) \
    X(music_player_prev) \
    X(music_player_resume) \
    X(music_player_seek) \
    X(music_player_set_mode) \
    X(music_player_set_playlist) \
    X(music_player_set_playlist_refs) \
    X(music_player_set_position_callback) \
    X(music_player_set_state_callback) \
    X(music_player_set_track_callback) \
    X(music_player_stop)

#define HAL_MUSIC_FIELD(n) __typeof__(n) *n;
static struct { HAL_MUSIC_ENGINE_FUNCS(HAL_MUSIC_FIELD) } s_eng;
static pthread_once_t s_once = PTHREAD_ONCE_INIT;
static int s_ok;

static void hal_music_load(void)
{
    const char *missing = NULL;
    void *h = dlopen(HAL_MUSIC_ENGINE_LIB, RTLD_NOW | RTLD_LOCAL);

    if (!h) {
        fprintf(stderr, "[hal_music] engine unavailable: %s\n", dlerror());
        return;
    }
#define HAL_MUSIC_LOAD(n) \
    if (!missing && !(s_eng.n = (__typeof__(s_eng.n))dlsym(h, #n))) \
        missing = #n;
    HAL_MUSIC_ENGINE_FUNCS(HAL_MUSIC_LOAD)
#undef HAL_MUSIC_LOAD
    if (missing) {
        fprintf(stderr, "[hal_music] %s lacks %s, music disabled\n", HAL_MUSIC_ENGINE_LIB, missing);
        memset(&s_eng, 0, sizeof(s_eng));
        dlclose(h);
        return;
    }
    s_ok = 1;
}

int hal_music_available(void)
{
    pthread_once(&s_once, hal_music_load);
    return s_ok;
}

int hal_music_list_append(MusicList *list, const MusicInfo *info)
{
    return hal_music_available() ? s_eng.music_list_append(list, info) : -1;
}

MusicList *hal_music_list_create(int capacity)
{
    return hal_music_available() ? s_eng.music_list_create(capacity) : NULL;
}

void hal_music_list_destroy(MusicList *list)
{
    if (hal_music_available())
        s_eng.music_list_destroy(list);
}

void hal_music_list_swap_contents(MusicList *dst, MusicList *src)
{
    if (hal_music_available())
        s_eng.music_list_swap_contents(dst, src);
}

int hal_music_scan_directory_cancellable(MusicList *list, const char *dir_path, const volatile int *cancel_flag, int expected_gen, scan_progress_fn progress_cb, void *cb_ctx)
{
    return hal_music_available() ? s_eng.music_scan_directory_cancellable(list, dir_path, cancel_flag, expected_gen, progress_cb, cb_ctx) : -1;
}

int hal_music_scan_set_cache(const char *db_path)
{
    return hal_music_available() ? s_eng.music_scan_set_cache(db_path) : -1;
}

int hal_music_db_load(MusicList *list, const char *db_path)
{
    return hal_music_available() ? s_eng.music_db_load(list, db_path) : -1;
}

int hal_music_db_save(const MusicList *list, const char *db_path)
{
    return hal_music_available() ? s_eng.music_db_save(list, db_path) : -1;
}

int hal_music_parse_id3v2(const char *filepath, MusicInfo *info)
{
    return hal_music_available() ? s_eng.music_parse_id3v2(filepath, info) : -1;
}

MusicPlayerContext *hal_music_player_create(void)
{
    return hal_music_available() ? s_eng.music_player_create() : NULL;
}

void hal_music_player_destroy(MusicPlayerContext *ctx)
{
    if (hal_music_available())
        s_eng.music_player_destroy(ctx);
}

int hal_music_player_get_current_index(MusicPlayerContext *ctx)
{
    return hal_music_available() ? s_eng.music_player_get_current_index(ctx) : -1;
}

int hal_music_player_get_playlist_count(MusicPlayerContext *ctx)
{
    return hal_music_available() ? s_eng.music_player_get_playlist_count(ctx) : -1;
}

PlayerState hal_music_player_get_state(MusicPlayerContext *ctx)
{
    return hal_music_available() ? s_eng.music_player_get_state(ctx) : PLAYER_STATE_ERROR;
}

const TrackRef *hal_music_player_get_track_ref(MusicPlayerContext *ctx, int index)
{
    return hal_music_available() ? s_eng.music_player_get_track_ref(ctx, index) : NULL;
}

int hal_music_player_next(MusicPlayerContext *ctx)
{
    return hal_music_available() ? s_eng.music_player_next(ctx) : -1;
}

int hal_music_player_pause(MusicPlayerContext *ctx)
{
    return hal_music_available() ? s_eng.music_player_pause(ctx) : -1;
}

int hal_music_player_play(MusicPlayerContext *ctx, int index)
{
    return hal_music_available() ? s_eng.music_player_play(ctx, index) : -1;
}

int hal_music_player_prev(MusicPlayerContext *ctx)
{
    return hal_music_available() ? s_eng.music_player_prev(ctx) : -1;
}

int hal_music_player_resume(MusicPlayerContext *ctx)
{
    return hal_music_available() ? s_eng.music_player_resume(ctx) : -1;
}

int hal_music_player_seek(MusicPlayerContext *ctx, int position_ms)
{
    return hal_music_available() ? s_eng.music_player_seek(ctx, position_ms) : -1;
}

void hal_music_player_set_mode(MusicPlayerContext *ctx, PlayMode mode)
{
    if (hal_music_available())
        s_eng.music_player_set_mode(ctx, mode);
}

int hal_music_player_set_playlist(MusicPlayerContext *ctx, const MusicList *list)
{
    return hal_music_available() ? s_eng.music_player_set_playlist(ctx, list) : -1;
}

int hal_music_player_set_playlist_refs(MusicPlayerContext *ctx, const TrackRef *refs, int count)
{
    return hal_music_available() ? s_eng.music_player_set_playlist_refs(ctx, refs, count) : -1;
}

void hal_music_player_set_position_callback(MusicPlayerContext *ctx, on_position_changed_fn cb, void *user_data)
{
    if (hal_music_available())
        s_eng.music_player_set_position_callback(ctx, cb, user_data);
}

void hal_music_player_set_state_callback(MusicPlayerContext *ctx, on_state_changed_fn cb, void *user_data)
{
    if (hal_music_available())
        s_eng.music_player_set_state_callback(ctx, cb, user_data);
}

void hal_music_player_set_track_callback(MusicPlayerContext *ctx, on_track_changed_fn cb, void *user_data)
{
    if (hal_music_available())
        s_eng.music_player_set_track_callback(ctx, cb, user_data);
}

int hal_music_player_stop(MusicPlayerContext *ctx)
{
    return hal_music_available() ? s_eng.music_player_stop(ctx) : -1;
}

#endif
