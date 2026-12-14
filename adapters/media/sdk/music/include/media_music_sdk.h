#ifndef __MEDIA_MUSIC_ENGINE_ENGINE_H__
#define __MEDIA_MUSIC_ENGINE_ENGINE_H__

#include "media_music_types.h"

#ifdef __cplusplus
extern "C" {
#endif

int music_list_append(MusicList *list, const MusicInfo *info);
MusicList *music_list_create(int capacity);
void music_list_destroy(MusicList *list);
void music_list_swap_contents(MusicList *dst, MusicList *src);
int music_scan_directory_cancellable(MusicList *list, const char *dir_path, const volatile int *cancel_flag, int expected_gen, scan_progress_fn progress_cb, void *cb_ctx);
int music_scan_set_cache(const char *db_path);
int music_db_load(MusicList *list, const char *db_path);
int music_db_save(const MusicList *list, const char *db_path);
int music_parse_id3v2(const char *filepath, MusicInfo *info);
MusicPlayerContext *music_player_create(void);
void music_player_destroy(MusicPlayerContext *ctx);
int music_player_get_current_index(MusicPlayerContext *ctx);
int music_player_get_playlist_count(MusicPlayerContext *ctx);
PlayerState music_player_get_state(MusicPlayerContext *ctx);
const TrackRef *music_player_get_track_ref(MusicPlayerContext *ctx, int index);
int music_player_next(MusicPlayerContext *ctx);
int music_player_pause(MusicPlayerContext *ctx);
int music_player_play(MusicPlayerContext *ctx, int index);
int music_player_prev(MusicPlayerContext *ctx);
int music_player_resume(MusicPlayerContext *ctx);
int music_player_seek(MusicPlayerContext *ctx, int position_ms);
void music_player_set_mode(MusicPlayerContext *ctx, PlayMode mode);
int music_player_set_playlist(MusicPlayerContext *ctx, const MusicList *list);
int music_player_set_playlist_refs(MusicPlayerContext *ctx, const TrackRef *refs, int count);
void music_player_set_position_callback(MusicPlayerContext *ctx, on_position_changed_fn cb, void *user_data);
void music_player_set_state_callback(MusicPlayerContext *ctx, on_state_changed_fn cb, void *user_data);
void music_player_set_track_callback(MusicPlayerContext *ctx, on_track_changed_fn cb, void *user_data);
int music_player_stop(MusicPlayerContext *ctx);

#ifdef __cplusplus
}
#endif

#endif
