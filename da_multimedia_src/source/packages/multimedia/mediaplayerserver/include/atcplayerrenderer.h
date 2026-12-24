#ifndef ATC_PLAYER_RENDERER_H
#define ATC_PLAYER_RENDERER_H

#include <linux/types.h>
#include "AHandler.h"
#include "ALooper.h"

struct _IAtcSurface;
typedef struct _IAtcSurface IAtcSurface;
class TimeSource;
class AtcVideoDecoder;
class AVCodecBuffer;

class AtcRenderer : public AHandler {
public:
    AtcRenderer();
    ~AtcRenderer();

    bool setVideoSurface(void *surface);
    IAtcSurface *surface() const;

    bool prepareClock(bool hasAudio);
    void releaseClock();
    void startClock();
    void pauseClock();
    void resetClock(__s64 timeUs = 0);
    TimeSource *clock() const;
    bool usesAudioMaster() const;

    bool renderVideoFrame(AtcVideoDecoder *decoder, AVCodecBuffer *buffer);
    void resetVideoSync();
    void onVideoFrameRendered(__s64 ptsUs);
    __s64 getPositionMs() const;

protected:
    virtual void onMessageReceived(AMessage *msg);

private:
    IAtcSurface *surface_;
    TimeSource *clock_;
    bool useAudioMaster_;
    bool firstVideoFrame_;
    int droppedFrameCount_;      // 连续丢帧计数，达到上限后强制 show 一帧避免全丢
    __s64 currentPositionMs_;
    __s64 lateDropThresholdUs_;
    __s64 earlyWaitThresholdUs_;
    ALooper *mLooper;
};

#endif
