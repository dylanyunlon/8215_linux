#ifndef MEDIA_VIDEO_CORE_H
#define MEDIA_VIDEO_CORE_H

#include "media_video.h"
#include "media_video_engine.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mv_ctx mv_ctx_t;

mv_ctx_t *mv_ctx_create(const media_video_engine_t *engine, const media_video_platform_t *platform);
void mv_ctx_destroy(mv_ctx_t *c);
void mv_ctx_poll(mv_ctx_t *c);
void mv_ctx_set_platform(mv_ctx_t *c, const media_video_platform_t *platform);
int mv_ctx_set_frame_sink(mv_ctx_t *c, media_video_frame_fn fn, void *user, int pix_fmt, int max_width,
                          int max_height);
int mv_ctx_set_window(mv_ctx_t *c, int x, int y, int w, int h);
int mv_ctx_set_audio_device(mv_ctx_t *c, const char *device);
int mv_ctx_set_scan_root(mv_ctx_t *c, const char *path);
void mv_ctx_set_driving_watch(mv_ctx_t *c, bool enabled);
int mv_ctx_select(mv_ctx_t *c, bool active);
int mv_ctx_rescan(mv_ctx_t *c);
int mv_ctx_get_items(mv_ctx_t *c, int first, media_video_item_t *items, int capacity, uint32_t *revision);
int mv_ctx_get_folders(mv_ctx_t *c, int first, char (*names)[MEDIA_VIDEO_NAME_MAX], int capacity,
                       uint32_t *revision);
int mv_ctx_play_index(mv_ctx_t *c, int index, uint32_t revision);
int mv_ctx_play_path(mv_ctx_t *c, const char *path);
int mv_ctx_play(mv_ctx_t *c);
int mv_ctx_play_pause(mv_ctx_t *c);
int mv_ctx_pause(mv_ctx_t *c);
int mv_ctx_next(mv_ctx_t *c);
int mv_ctx_previous(mv_ctx_t *c);
int mv_ctx_stop(mv_ctx_t *c);
int mv_ctx_seek(mv_ctx_t *c, int position_ms);
int mv_ctx_set_repeat(mv_ctx_t *c, media_video_repeat_t repeat);
void mv_ctx_storage_event(mv_ctx_t *c, bool mounted, const char *mount_point);
void mv_ctx_get_snapshot(mv_ctx_t *c, media_video_snapshot_t *snapshot);
bool mv_ctx_wait_idle(mv_ctx_t *c, int timeout_ms);

#ifdef __cplusplus
}
#endif

#endif
