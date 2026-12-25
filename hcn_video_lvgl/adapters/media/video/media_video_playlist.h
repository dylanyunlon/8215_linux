#ifndef MEDIA_VIDEO_PLAYLIST_H
#define MEDIA_VIDEO_PLAYLIST_H

#include "media_video.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MV_HISTORY_MAX 64

typedef struct {
    int count;
    int current;
    media_video_repeat_t repeat;
    int *pool;
    int pool_count;
    int history[MV_HISTORY_MAX];
    int history_count;
    unsigned rng;
} mv_playlist_t;

void mv_playlist_init(mv_playlist_t *pl, unsigned seed);
void mv_playlist_free(mv_playlist_t *pl);
int mv_playlist_reset(mv_playlist_t *pl, int count, int current);
void mv_playlist_set_repeat(mv_playlist_t *pl, media_video_repeat_t repeat);
void mv_playlist_select(mv_playlist_t *pl, int index);
int mv_playlist_next(mv_playlist_t *pl, bool automatic);
int mv_playlist_prev(mv_playlist_t *pl);

#ifdef __cplusplus
}
#endif

#endif
