#ifndef VIDEO_BACKEND_H
#define VIDEO_BACKEND_H

#include <string>

#include "atcsurface.h"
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
    virtual int duration_ms() = 0;
    virtual void set_audio_device(const std::string &device) { (void)device; }
};

PlayBackend *video_hw_create(const BackendSink &sink, int start_timeout_ms, int settle_ms);

#ifndef HCN_VIDEO_SOFT
static inline int video_soft_available(void) { return 0; }
#endif

#endif
