#ifndef VIDEO_BACKEND_H
#define VIDEO_BACKEND_H

#include <string>

#include "atcsurface.h"
#include "video_audio.h"
#include "video_internal.h"

struct BackendSink {
    void (*on_state)(void *user, VideoState state);
    void (*on_reason)(void *user, VideoReason reason, int detail);
    void *user;
};

class PlayBackend {
public:
    virtual ~PlayBackend() {}
    virtual bool open(const std::string &path, IAtcSurface *surface) = 0;
    virtual bool play() = 0;
    virtual bool pause() = 0;
    virtual bool resume() = 0;
    virtual void stop() = 0;
    virtual int seek(int position_ms) = 0;
    virtual int position_ms() = 0;
    virtual int last_position_ms() { return position_ms(); }
    virtual int duration_ms() = 0;
    virtual void set_audio_device(const std::string &device) { (void)device; }
    virtual void set_duration_hint(int duration_ms) { (void)duration_ms; }
    virtual int stats(VideoStats *s) { (void)s; return -1; }
};

static inline void video_fit_size(int vw, int vh, int mw, int mh, int *ow, int *oh)
{
    double scale = 1.0;
    if (mw <= 0) mw = vw;
    if (mh <= 0) mh = vh;
    if (vw > mw) scale = (double)mw / vw;
    if (vh * scale > mh) scale = (double)mh / vh;
    *ow = ((int)(vw * scale)) & ~1;
    *oh = ((int)(vh * scale)) & ~1;
    if (*ow < 2) *ow = 2;
    if (*oh < 2) *oh = 2;
}

struct SoftOptions {
    int sink;
    int pix_fmt;
    int out_max_w;
    int out_max_h;
    VideoFrameCb frame_cb;
    void *frame_user;
    AudioSinkFactory audio_factory;
    std::string audio_device;
    std::string audio_codecs;
    int start_timeout_ms;
    int decode_delay_ms;
    int startup_delay_ms;
    int fast_pixels;
};

PlayBackend *video_hw_create(const BackendSink &sink, int start_timeout_ms, int settle_ms);
PlayBackend *video_soft_create(const BackendSink &sink, const SoftOptions &opts);
int video_soft_available(void);

void video_player_test_set_audio_factory(VideoPlayer *p, AudioSinkFactory factory);
void video_player_test_set_decode_delay(VideoPlayer *p, int delay_ms);
void video_player_test_set_startup_delay(VideoPlayer *p, int delay_ms);

#endif
