#ifndef __HAL_MUSIC_H__
#define __HAL_MUSIC_H__

#include "hal_music_types.h"

#ifdef __cplusplus
extern "C" {
#endif

int hal_music_available(void);
int hal_music_list_append(MusicList *list, const MusicInfo *info);
MusicList *hal_music_list_create(int capacity);
void hal_music_list_destroy(MusicList *list);
void hal_music_list_swap_contents(MusicList *dst, MusicList *src);
int hal_music_scan_directory_cancellable(MusicList *list, const char *dir_path, const volatile int *cancel_flag, int expected_gen, scan_progress_fn progress_cb, void *cb_ctx);
int hal_music_scan_set_cache(const char *db_path);
int hal_music_db_load(MusicList *list, const char *db_path);
int hal_music_db_save(const MusicList *list, const char *db_path);
int hal_music_parse_id3v2(const char *filepath, MusicInfo *info);
MusicPlayerContext *hal_music_player_create(void);
void hal_music_player_destroy(MusicPlayerContext *ctx);
int hal_music_player_get_current_index(MusicPlayerContext *ctx);
int hal_music_player_get_playlist_count(MusicPlayerContext *ctx);
PlayerState hal_music_player_get_state(MusicPlayerContext *ctx);
const TrackRef *hal_music_player_get_track_ref(MusicPlayerContext *ctx, int index);
int hal_music_player_next(MusicPlayerContext *ctx);
int hal_music_player_pause(MusicPlayerContext *ctx);
int hal_music_player_play(MusicPlayerContext *ctx, int index);
int hal_music_player_prev(MusicPlayerContext *ctx);
int hal_music_player_resume(MusicPlayerContext *ctx);
int hal_music_player_seek(MusicPlayerContext *ctx, int position_ms);
void hal_music_player_set_mode(MusicPlayerContext *ctx, PlayMode mode);
int hal_music_player_set_playlist(MusicPlayerContext *ctx, const MusicList *list);
int hal_music_player_set_playlist_refs(MusicPlayerContext *ctx, const TrackRef *refs, int count);
void hal_music_player_set_position_callback(MusicPlayerContext *ctx, on_position_changed_fn cb, void *user_data);
void hal_music_player_set_state_callback(MusicPlayerContext *ctx, on_state_changed_fn cb, void *user_data);
void hal_music_player_set_track_callback(MusicPlayerContext *ctx, on_track_changed_fn cb, void *user_data);
int hal_music_player_stop(MusicPlayerContext *ctx);

#ifdef __cplusplus
}
#endif

#endif
