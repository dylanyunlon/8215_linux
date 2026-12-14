#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "media_music_engine.h"
#include "media_music_sdk.h"

#define MEDIA_MUSIC_ENGINE_ENGINE_LIB "libmusicplayer.so"

#define MEDIA_MUSIC_ENGINE_ENGINE_FUNCS(X)                                                         \
    X(music_list_append)                                                                           \
    X(music_list_create)                                                                           \
    X(music_list_destroy)                                                                          \
    X(music_list_swap_contents)                                                                    \
    X(music_scan_directory_cancellable)                                                            \
    X(music_scan_set_cache)                                                                        \
    X(music_db_load)                                                                               \
    X(music_db_save)                                                                               \
    X(music_parse_id3v2)                                                                           \
    X(music_player_create)                                                                         \
    X(music_player_destroy)                                                                        \
    X(music_player_get_current_index)                                                              \
    X(music_player_get_playlist_count)                                                             \
    X(music_player_get_state)                                                                      \
    X(music_player_get_track_ref)                                                                  \
    X(music_player_next)                                                                           \
    X(music_player_pause)                                                                          \
    X(music_player_play)                                                                           \
    X(music_player_prev)                                                                           \
    X(music_player_resume)                                                                         \
    X(music_player_seek)                                                                           \
    X(music_player_set_mode)                                                                       \
    X(music_player_set_playlist)                                                                   \
    X(music_player_set_playlist_refs)                                                              \
    X(music_player_set_position_callback)                                                          \
    X(music_player_set_state_callback)                                                             \
    X(music_player_set_track_callback)                                                             \
    X(music_player_stop)

#define MEDIA_MUSIC_ENGINE_FIELD(n) __typeof__(n) *n;
static struct {
    MEDIA_MUSIC_ENGINE_ENGINE_FUNCS(MEDIA_MUSIC_ENGINE_FIELD)
} s_eng;
static pthread_once_t s_once = PTHREAD_ONCE_INIT;
static int s_ok;

/*
 * pthread_once 保证只解析一次 SDK 符号；任一必需符号缺失就禁用整个后端。
 * 成功后保持 dlopen 句柄存活，函数表及 SDK 创建的对象依赖该库生命周期。
 */
static void media_music_engine_load(void)
{
    const char *missing = NULL;
    void *h = dlopen(MEDIA_MUSIC_ENGINE_ENGINE_LIB, RTLD_NOW | RTLD_LOCAL);

    if (!h) {
        fprintf(stderr, "[hal_music] engine unavailable: %s\n", dlerror());
        return;
    }
#define MEDIA_MUSIC_ENGINE_LOAD(n)                                                                 \
    if (!missing && !(s_eng.n = (__typeof__(s_eng.n))dlsym(h, #n)))                                \
        missing = #n;
    MEDIA_MUSIC_ENGINE_ENGINE_FUNCS(MEDIA_MUSIC_ENGINE_LOAD)
#undef MEDIA_MUSIC_ENGINE_LOAD
    if (missing) {
        fprintf(stderr, "[hal_music] %s lacks %s, music disabled\n", MEDIA_MUSIC_ENGINE_ENGINE_LIB,
                missing);
        memset(&s_eng, 0, sizeof(s_eng));
        dlclose(h);
        return;
    }
    s_ok = 1;
}

int media_music_engine_available(void)
{
    pthread_once(&s_once, media_music_engine_load);
    return s_ok;
}

int media_music_engine_list_append(MusicList *list, const MusicInfo *info)
{
    return media_music_engine_available() ? s_eng.music_list_append(list, info) : -1;
}

MusicList *media_music_engine_list_create(int capacity)
{
    return media_music_engine_available() ? s_eng.music_list_create(capacity) : NULL;
}

void media_music_engine_list_destroy(MusicList *list)
{
    if (media_music_engine_available())
        s_eng.music_list_destroy(list);
}

void media_music_engine_list_swap_contents(MusicList *dst, MusicList *src)
{
    if (media_music_engine_available())
        s_eng.music_list_swap_contents(dst, src);
}

int media_music_engine_scan_directory_cancellable(MusicList *list, const char *dir_path,
                                                  const volatile int *cancel_flag, int expected_gen,
                                                  scan_progress_fn progress_cb, void *cb_ctx)
{
    return media_music_engine_available()
               ? s_eng.music_scan_directory_cancellable(list, dir_path, cancel_flag, expected_gen,
                                                        progress_cb, cb_ctx)
               : -1;
}

int media_music_engine_scan_set_cache(const char *db_path)
{
    return media_music_engine_available() ? s_eng.music_scan_set_cache(db_path) : -1;
}

int media_music_engine_db_load(MusicList *list, const char *db_path)
{
    return media_music_engine_available() ? s_eng.music_db_load(list, db_path) : -1;
}

int media_music_engine_db_save(const MusicList *list, const char *db_path)
{
    return media_music_engine_available() ? s_eng.music_db_save(list, db_path) : -1;
}

int media_music_engine_parse_id3v2(const char *filepath, MusicInfo *info)
{
    return media_music_engine_available() ? s_eng.music_parse_id3v2(filepath, info) : -1;
}

MusicPlayerContext *media_music_engine_player_create(void)
{
    return media_music_engine_available() ? s_eng.music_player_create() : NULL;
}

void media_music_engine_player_destroy(MusicPlayerContext *ctx)
{
    if (media_music_engine_available())
        s_eng.music_player_destroy(ctx);
}

int media_music_engine_player_get_current_index(MusicPlayerContext *ctx)
{
    return media_music_engine_available() ? s_eng.music_player_get_current_index(ctx) : -1;
}

int media_music_engine_player_get_playlist_count(MusicPlayerContext *ctx)
{
    return media_music_engine_available() ? s_eng.music_player_get_playlist_count(ctx) : -1;
}

PlayerState media_music_engine_player_get_state(MusicPlayerContext *ctx)
{
    return media_music_engine_available() ? s_eng.music_player_get_state(ctx) : PLAYER_STATE_ERROR;
}

const TrackRef *media_music_engine_player_get_track_ref(MusicPlayerContext *ctx, int index)
{
    return media_music_engine_available() ? s_eng.music_player_get_track_ref(ctx, index) : NULL;
}

int media_music_engine_player_next(MusicPlayerContext *ctx)
{
    return media_music_engine_available() ? s_eng.music_player_next(ctx) : -1;
}

int media_music_engine_player_pause(MusicPlayerContext *ctx)
{
    return media_music_engine_available() ? s_eng.music_player_pause(ctx) : -1;
}

int media_music_engine_player_play(MusicPlayerContext *ctx, int index)
{
    return media_music_engine_available() ? s_eng.music_player_play(ctx, index) : -1;
}

int media_music_engine_player_prev(MusicPlayerContext *ctx)
{
    return media_music_engine_available() ? s_eng.music_player_prev(ctx) : -1;
}

int media_music_engine_player_resume(MusicPlayerContext *ctx)
{
    return media_music_engine_available() ? s_eng.music_player_resume(ctx) : -1;
}

int media_music_engine_player_seek(MusicPlayerContext *ctx, int position_ms)
{
    return media_music_engine_available() ? s_eng.music_player_seek(ctx, position_ms) : -1;
}

void media_music_engine_player_set_mode(MusicPlayerContext *ctx, PlayMode mode)
{
    if (media_music_engine_available())
        s_eng.music_player_set_mode(ctx, mode);
}

int media_music_engine_player_set_playlist(MusicPlayerContext *ctx, const MusicList *list)
{
    return media_music_engine_available() ? s_eng.music_player_set_playlist(ctx, list) : -1;
}

int media_music_engine_player_set_playlist_refs(MusicPlayerContext *ctx, const TrackRef *refs,
                                                int count)
{
    return media_music_engine_available() ? s_eng.music_player_set_playlist_refs(ctx, refs, count)
                                          : -1;
}

void media_music_engine_player_set_position_callback(MusicPlayerContext *ctx,
                                                     on_position_changed_fn cb, void *user_data)
{
    if (media_music_engine_available())
        s_eng.music_player_set_position_callback(ctx, cb, user_data);
}

void media_music_engine_player_set_state_callback(MusicPlayerContext *ctx, on_state_changed_fn cb,
                                                  void *user_data)
{
    if (media_music_engine_available())
        s_eng.music_player_set_state_callback(ctx, cb, user_data);
}

void media_music_engine_player_set_track_callback(MusicPlayerContext *ctx, on_track_changed_fn cb,
                                                  void *user_data)
{
    if (media_music_engine_available())
        s_eng.music_player_set_track_callback(ctx, cb, user_data);
}

int media_music_engine_player_stop(MusicPlayerContext *ctx)
{
    return media_music_engine_available() ? s_eng.music_player_stop(ctx) : -1;
}
