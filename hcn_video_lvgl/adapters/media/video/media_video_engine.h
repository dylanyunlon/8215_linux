#ifndef MEDIA_VIDEO_ENGINE_H
#define MEDIA_VIDEO_ENGINE_H

#include "media_video.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    MV_ENGINE_STATE_IDLE = 0,
    MV_ENGINE_STATE_OPENING,
    MV_ENGINE_STATE_READY,
    MV_ENGINE_STATE_PLAYING,
    MV_ENGINE_STATE_PAUSED,
    MV_ENGINE_STATE_STOPPED,
    MV_ENGINE_STATE_ENDED,
    MV_ENGINE_STATE_ERROR
};

typedef void (*mv_engine_state_fn)(int state, void *user);
typedef void (*mv_engine_reason_fn)(int reason, int detail, void *user);

typedef struct {
    void *(*create)(void);
    void (*destroy)(void *player);
    void (*set_callbacks)(void *player, mv_engine_state_fn state_fn, mv_engine_reason_fn reason_fn,
                          void *user);
    int (*set_frame_callback)(void *player, media_video_frame_fn fn, void *user, int pix_fmt,
                              int max_width, int max_height);
    int (*set_window)(void *player, int x, int y, int w, int h);
    int (*set_audio_device)(void *player, const char *device);
    int (*show)(void *player);
    int (*hide)(void *player);
    int (*open)(void *player, const char *path);
    int (*play)(void *player);
    int (*pause)(void *player);
    int (*resume)(void *player);
    int (*stop)(void *player);
    int (*seek)(void *player, int position_ms);
    int (*position_ms)(void *player);
    int (*duration_ms)(void *player);
    int (*state)(void *player);
    int (*backend)(void *player);
} media_video_engine_t;

int media_video_engine_load(media_video_engine_t *engine);
void media_video_engine_stub(media_video_engine_t *engine);

#ifdef __cplusplus
}
#endif

#endif
