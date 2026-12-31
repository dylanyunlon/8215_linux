#ifndef MEDIA_VIDEO_H
#define MEDIA_VIDEO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MEDIA_VIDEO_PATH_MAX 512
#define MEDIA_VIDEO_NAME_MAX 128

typedef enum {
    MEDIA_VIDEO_REPEAT_QUEUE = 0,
    MEDIA_VIDEO_REPEAT_ONE,
    MEDIA_VIDEO_REPEAT_RANDOM
} media_video_repeat_t;

typedef enum {
    MEDIA_VIDEO_STATE_IDLE = 0,
    MEDIA_VIDEO_STATE_OPENING,
    MEDIA_VIDEO_STATE_PLAYING,
    MEDIA_VIDEO_STATE_PAUSED,
    MEDIA_VIDEO_STATE_STOPPED,
    MEDIA_VIDEO_STATE_ERROR
} media_video_state_t;

typedef struct {
    char path[MEDIA_VIDEO_PATH_MAX];
    char title[MEDIA_VIDEO_NAME_MAX];
    char folder[MEDIA_VIDEO_NAME_MAX];
    int64_t size;
} media_video_item_t;

typedef struct {
    media_video_state_t state;
    int index;
    int count;
    int position_ms;
    int duration_ms;
    media_video_repeat_t repeat;
    bool scanning;
    bool can_watch;
    bool restricted;
    bool single;
    int reason;
    int reason_detail;
    int skipped;
    int backend;
    uint32_t revision;
    uint32_t reason_seq;
    char path[MEDIA_VIDEO_PATH_MAX];
    char title[MEDIA_VIDEO_NAME_MAX];
} media_video_snapshot_t;

typedef struct {
    int (*audio_acquire)(void *user);
    void (*audio_release)(void *user);
    int (*is_parked)(void *user);
    long long (*now_ms)(void *user);
    void *user;
} media_video_platform_t;

typedef void (*media_video_frame_fn)(const uint8_t *data, int width, int height, int stride,
                                     int pix_fmt, long long pts_ms, void *user);

int media_video_init(void);
void media_video_deinit(void);
void media_video_poll(void);

void media_video_set_platform(const media_video_platform_t *platform);
int media_video_set_frame_sink(media_video_frame_fn fn, void *user, int pix_fmt, int max_width,
                               int max_height);
int media_video_set_window(int x, int y, int w, int h);
int media_video_set_audio_device(const char *device);
int media_video_set_scan_root(const char *path);
void media_video_set_driving_watch(bool enabled);

int media_video_select(bool active);
int media_video_rescan(void);
int media_video_get_items(int first, media_video_item_t *items, int capacity, uint32_t *revision);
int media_video_get_folders(int first, char (*names)[MEDIA_VIDEO_NAME_MAX], int capacity,
                            uint32_t *revision);
int media_video_play_index(int index, uint32_t revision);
int media_video_play_path(const char *path);
int media_video_play(void);
int media_video_play_pause(void);
int media_video_pause(void);
int media_video_next(void);
int media_video_previous(void);
int media_video_stop(void);
int media_video_seek(int position_ms);
int media_video_set_repeat(media_video_repeat_t repeat);
void media_video_storage_event(bool mounted, const char *mount_point);
void media_video_get_snapshot(media_video_snapshot_t *snapshot);

#ifdef __cplusplus
}
#endif

#endif
