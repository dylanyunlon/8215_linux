#ifndef VIDEO_PLAYER_H
#define VIDEO_PLAYER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct VideoPlayer VideoPlayer;

typedef enum {
    VIDEO_STATE_IDLE = 0,
    VIDEO_STATE_OPENING,
    VIDEO_STATE_READY,
    VIDEO_STATE_PLAYING,
    VIDEO_STATE_PAUSED,
    VIDEO_STATE_STOPPED,
    VIDEO_STATE_ENDED,
    VIDEO_STATE_ERROR
} VideoState;

typedef enum {
    VIDEO_BACKEND_NONE = 0,
    VIDEO_BACKEND_HW,
    VIDEO_BACKEND_SOFT
} VideoBackend;

typedef enum {
    VIDEO_PREFER_AUTO = 0,
    VIDEO_PREFER_HW,
    VIDEO_PREFER_SOFT
} VideoPrefer;

typedef enum {
    VIDEO_REASON_NONE = 0,
    VIDEO_REASON_OPEN_FAILED,
    VIDEO_REASON_NO_VIDEO_STREAM,
    VIDEO_REASON_VIDEO_RESOLUTION,
    VIDEO_REASON_VIDEO_BITRATE,
    VIDEO_REASON_VIDEO_FRAMERATE,
    VIDEO_REASON_VIDEO_CODEC,
    VIDEO_REASON_VIDEO_PROFILE,
    VIDEO_REASON_VIDEO_PARSER,
    VIDEO_REASON_AUDIO_BITRATE,
    VIDEO_REASON_AUDIO_SAMPLERATE,
    VIDEO_REASON_AUDIO_CODEC,
    VIDEO_REASON_AUDIO_PROFILE,
    VIDEO_REASON_AUDIO_CHANNELS,
    VIDEO_REASON_AUDIO_PARSER,
    VIDEO_REASON_SEEK_UNSUPPORTED,
    VIDEO_REASON_VIDEO_DATA,
    VIDEO_REASON_AUDIO_DATA,
    VIDEO_REASON_DECODER_ERROR,
    VIDEO_REASON_SERVER_DIED,
    VIDEO_REASON_SURFACE,
    VIDEO_REASON_AUDIO_DEVICE,
    VIDEO_REASON_BACKEND_UNAVAILABLE,
    VIDEO_REASON_COUNT
} VideoReason;

typedef enum {
    VIDEO_SOFT_SINK_FRAME = 0,
    VIDEO_SOFT_SINK_SURFACE
} VideoSoftSink;

typedef enum {
    VIDEO_PIX_RGB565 = 1,
    VIDEO_PIX_BGRA = 2
} VideoPixFormat;

typedef struct {
    const uint8_t *data;
    int width;
    int height;
    int stride;
    int pix_fmt;
    int64_t pts_ms;
} VideoFrame;

typedef struct {
    int decoded;
    int rendered;
    int dropped;
    int degrade_level;
    int late_avg_ms;
    int late_max_ms;
    int sws_us_avg;
    int cb_us_avg;
} VideoStats;

typedef struct {
    int max_width;
    int max_height;
    int max_fps;
    int max_bitrate_kbps;
} VideoLimits;

typedef struct {
    char container[48];
    char video_codec[32];
    char audio_codec[32];
    int has_video;
    int has_audio;
    int probe_incomplete;
    int width;
    int height;
    int fps_x100;
    int video_bitrate_kbps;
    int audio_bitrate_kbps;
    int audio_rate;
    int audio_channels;
    int64_t duration_ms;
} VideoMediaInfo;

typedef struct {
    VideoPrefer prefer;
    int surface_width;
    int surface_height;
    int window_x;
    int window_y;
    int window_w;
    int window_h;
    int zorder;
    int window_fit;
    int soft_pix_fmt;
    VideoSoftSink soft_sink;
    int hw_start_timeout_ms;
    int soft_start_timeout_ms;
    int hw_settle_ms;
    VideoLimits hw_limits;
    VideoLimits soft_limits;
    const char *hw_video_codecs;
    const char *soft_video_codecs;
    const char *soft_audio_codecs;
    const char *audio_device;
    int soft_fast_pixels;
} VideoPlayerConfig;

typedef void (*VideoStateCb)(VideoState state, void *user);
typedef void (*VideoReasonCb)(VideoReason reason, int detail, void *user);
typedef void (*VideoFrameCb)(const VideoFrame *frame, void *user);

void video_player_config_default(VideoPlayerConfig *cfg);

VideoPlayer *video_player_create(const VideoPlayerConfig *cfg);
void video_player_destroy(VideoPlayer *p);

void video_player_set_state_callback(VideoPlayer *p, VideoStateCb cb, void *user);
void video_player_set_reason_callback(VideoPlayer *p, VideoReasonCb cb, void *user);

int video_player_set_frame_callback(VideoPlayer *p, VideoFrameCb cb, void *user, int pix_fmt,
                                    int max_width, int max_height);

int video_player_set_window(VideoPlayer *p, int x, int y, int w, int h);
int video_player_set_zorder(VideoPlayer *p, int zorder);
int video_player_show(VideoPlayer *p);
int video_player_hide(VideoPlayer *p);
int video_player_set_audio_device(VideoPlayer *p, const char *device);

int video_player_probe(const char *path, VideoMediaInfo *info);
int video_player_check(const VideoPlayerConfig *cfg, const VideoMediaInfo *info,
                       VideoBackend *backend, VideoReason *reason);

int video_player_open(VideoPlayer *p, const char *path);
int video_player_play(VideoPlayer *p);
int video_player_pause(VideoPlayer *p);
int video_player_resume(VideoPlayer *p);
int video_player_stop(VideoPlayer *p);
int video_player_seek(VideoPlayer *p, int position_ms);

int video_player_get_position_ms(VideoPlayer *p);
int video_player_get_duration_ms(VideoPlayer *p);
VideoState video_player_get_state(VideoPlayer *p);
VideoBackend video_player_get_backend(VideoPlayer *p);
VideoReason video_player_get_reason(VideoPlayer *p);
int video_player_get_info(VideoPlayer *p, VideoMediaInfo *info);
int video_player_get_stats(VideoPlayer *p, VideoStats *stats);

const char *video_reason_name(VideoReason reason);
const char *video_state_name(VideoState state);

#ifdef __cplusplus
}
#endif

#endif
