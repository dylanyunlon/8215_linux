#include "dev_config.h"

#if MW_MUSIC_ENABLE

#include "hal_music.h"
#include "hal_music_engine.h"

int hal_music_list_append(MusicList *list, const MusicInfo *info)
{
    return music_list_append(list, info);
}

MusicList *hal_music_list_create(int capacity)
{
    return music_list_create(capacity);
}

void hal_music_list_destroy(MusicList *list)
{
    music_list_destroy(list);
}

void hal_music_list_swap_contents(MusicList *dst, MusicList *src)
{
    music_list_swap_contents(dst, src);
}

int hal_music_scan_directory_cancellable(MusicList *list, const char *dir_path, const volatile int *cancel_flag, int expected_gen, scan_progress_fn progress_cb, void *cb_ctx)
{
    return music_scan_directory_cancellable(list, dir_path, cancel_flag, expected_gen, progress_cb, cb_ctx);
}

int hal_music_scan_set_cache(const char *db_path)
{
    return music_scan_set_cache(db_path);
}

int hal_music_db_load(MusicList *list, const char *db_path)
{
    return music_db_load(list, db_path);
}

int hal_music_db_save(const MusicList *list, const char *db_path)
{
    return music_db_save(list, db_path);
}

int hal_music_parse_id3v2(const char *filepath, MusicInfo *info)
{
    return music_parse_id3v2(filepath, info);
}

MusicPlayerContext *hal_music_player_create(void)
{
    return music_player_create();
}

void hal_music_player_destroy(MusicPlayerContext *ctx)
{
    music_player_destroy(ctx);
}

int hal_music_player_get_current_index(MusicPlayerContext *ctx)
{
    return music_player_get_current_index(ctx);
}

int hal_music_player_get_playlist_count(MusicPlayerContext *ctx)
{
    return music_player_get_playlist_count(ctx);
}

PlayerState hal_music_player_get_state(MusicPlayerContext *ctx)
{
    return music_player_get_state(ctx);
}

const TrackRef *hal_music_player_get_track_ref(MusicPlayerContext *ctx, int index)
{
    return music_player_get_track_ref(ctx, index);
}

int hal_music_player_next(MusicPlayerContext *ctx)
{
    return music_player_next(ctx);
}

int hal_music_player_pause(MusicPlayerContext *ctx)
{
    return music_player_pause(ctx);
}

int hal_music_player_play(MusicPlayerContext *ctx, int index)
{
    return music_player_play(ctx, index);
}

int hal_music_player_prev(MusicPlayerContext *ctx)
{
    return music_player_prev(ctx);
}

int hal_music_player_resume(MusicPlayerContext *ctx)
{
    return music_player_resume(ctx);
}

int hal_music_player_seek(MusicPlayerContext *ctx, int position_ms)
{
    return music_player_seek(ctx, position_ms);
}

void hal_music_player_set_mode(MusicPlayerContext *ctx, PlayMode mode)
{
    music_player_set_mode(ctx, mode);
}

int hal_music_player_set_playlist(MusicPlayerContext *ctx, const MusicList *list)
{
    return music_player_set_playlist(ctx, list);
}

int hal_music_player_set_playlist_refs(MusicPlayerContext *ctx, const TrackRef *refs, int count)
{
    return music_player_set_playlist_refs(ctx, refs, count);
}

void hal_music_player_set_position_callback(MusicPlayerContext *ctx, on_position_changed_fn cb, void *user_data)
{
    music_player_set_position_callback(ctx, cb, user_data);
}

void hal_music_player_set_state_callback(MusicPlayerContext *ctx, on_state_changed_fn cb, void *user_data)
{
    music_player_set_state_callback(ctx, cb, user_data);
}

void hal_music_player_set_track_callback(MusicPlayerContext *ctx, on_track_changed_fn cb, void *user_data)
{
    music_player_set_track_callback(ctx, cb, user_data);
}

int hal_music_player_stop(MusicPlayerContext *ctx)
{
    return music_player_stop(ctx);
}

#endif
