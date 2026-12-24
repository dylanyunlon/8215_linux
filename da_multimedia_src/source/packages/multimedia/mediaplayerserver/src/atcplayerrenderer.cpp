#include <fcntl.h>
#include <libgen.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/fb.h>
#include <atcsurface.h>
#include "atcplayerrenderer.h"
#include "atcplayerdecoder.h"
#include "atcstctimesource.h"
#include "atctimesource.h"

#include "mm_log.h"
#ifdef LOG_TAG
#undef LOG_TAG
#endif
#define LOG_TAG "[MM][MP][RENDER]"

#define PRINT_INFO(format, arg...)   MMLOG_INFO(LOG_MOD_DT, format, ##arg)
#define PRINT_ERROR(format, arg...)  MMLOG_ERROR(LOG_MOD_DT, format, ##arg)

static bool getResolutionAndBpp(int *width, int *height, int *bpp)
{
    int fd = -1;
    struct fb_var_screeninfo varInfo;
    int logoBpp = 0;

    if (width == NULL || height == NULL || bpp == NULL)
        return false;

    fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) {
        PRINT_INFO("Error: open fbdev failed.");
        return false;
    }

    if (ioctl(fd, FBIOGET_VSCREENINFO, &varInfo) == -1) {
        PRINT_INFO("Error: get screen info failed.");
        close(fd);
        return false;
    }

    if (ioctl(fd, 0x00020027, &logoBpp) < 0) {
        PRINT_INFO("Error: get screen info failed.");
        close(fd);
        return false;
    }

    close(fd);
    *width = varInfo.xres;
    *height = varInfo.yres;
    *bpp = logoBpp;
    return true;
}

AtcRenderer::AtcRenderer()
    : AHandler(ALooper::create("ATCRenderer")), surface_(NULL), clock_(NULL), useAudioMaster_(false), firstVideoFrame_(true),
      droppedFrameCount_(0), currentPositionMs_(0), lateDropThresholdUs_(40000), earlyWaitThresholdUs_(2000000)
{
    mLooper = looper();
    if (mLooper) {
        mLooper->start();
    }
}

AtcRenderer::~AtcRenderer()
{
    releaseClock();
    surface_ = NULL;
    if (mLooper) {
        mLooper->stop(true);
        delete mLooper;
        mLooper = NULL;
    }
}

void AtcRenderer::onMessageReceived(AMessage *msg)
{
    // placeholder - will be implemented in future steps
}

bool AtcRenderer::setVideoSurface(void *surface)
{
    if (NULL == surface) {
        PRINT_ERROR("setVideoSurface invalid surface\r\n");
        return false;
    }

    surface_ = static_cast<IAtcSurface *>(surface);
    PRINT_INFO("MediaPlayer video surface set: %p", surface);
	
    return true;
}

IAtcSurface *AtcRenderer::surface() const
{
    return surface_;
}

bool AtcRenderer::prepareClock(bool hasAudio)
{
    releaseClock();

    clock_ = new AtcStcTimeSource();
    useAudioMaster_ = true;

    if (clock_ == NULL) {
        PRINT_ERROR("prepareClock failed, hasAudio:%d", hasAudio);
        return false;
    }

    clock_->setTimeUs(0);
    clock_->pause();
    currentPositionMs_ = 0;
    resetVideoSync();
    PRINT_INFO("media clock prepared, audio master:%d, hasAudio:%d", useAudioMaster_, hasAudio);
    return true;
}

void AtcRenderer::releaseClock()
{
    if (clock_ != NULL) {
        delete clock_;
        clock_ = NULL;
    }
    useAudioMaster_ = false;
}

void AtcRenderer::startClock()
{
    if (clock_ != NULL)
        clock_->start();
}

void AtcRenderer::pauseClock()
{
    if (clock_ != NULL)
        clock_->pause();
}

void AtcRenderer::resetClock(__s64 timeUs)
{
    if (clock_ != NULL) {
        clock_->pause();
        clock_->setTimeUs(timeUs);
    }
    currentPositionMs_ = timeUs / 1000;
    resetVideoSync();
}

TimeSource *AtcRenderer::clock() const
{
    return clock_;
}

bool AtcRenderer::usesAudioMaster() const
{
    return useAudioMaster_;
}

bool AtcRenderer::renderVideoFrame(AtcVideoDecoder *decoder, AVCodecBuffer *buffer)
{
    if (decoder == NULL || buffer == NULL)
        return false;

    __s64 ptsUs = buffer->pts();
    bool render = true;

    if (clock_ != NULL) {
        if (firstVideoFrame_) {
            firstVideoFrame_ = false;
            clock_->alignBaseToVideoPts(ptsUs);
            render = true;
            droppedFrameCount_ = 0;
        } else {
            __s64 nowUs = clock_->getVideoSyncTimeUs();
            __s64 diffUs = ptsUs - nowUs;
            PRINT_INFO("pts:%lldms, clock:%lldms, diffUs:%lldms",
                        ptsUs / 1000, nowUs / 1000, (diffUs) / 1000);

            if (diffUs > 0) {
                decoder->waitUs(diffUs);
                droppedFrameCount_ = 0;
            } else if (-diffUs > lateDropThresholdUs_) {
                if (droppedFrameCount_ >= 3) {
                    render = true;
                    droppedFrameCount_ = 0;
                    PRINT_INFO("force show late video frame after drops, pts:%lldms, clock:%lldms, late:%lldms",
                        ptsUs / 1000, nowUs / 1000, (-diffUs) / 1000);
                } else {
                    render = false;
                    droppedFrameCount_++;
                    PRINT_INFO("drop late video frame, pts:%lldms, clock:%lldms, late:%lldms, dropCount:%d",
                        ptsUs / 1000, nowUs / 1000, (-diffUs) / 1000, droppedFrameCount_);
                }
            } else {
                droppedFrameCount_ = 0;
            }
        }
    } else {
        firstVideoFrame_ = false;
    }

    bool ok = decoder->releaseOutputBuffer(buffer, render);
    if (render && ok)
        onVideoFrameRendered(ptsUs);

    return ok;
}

void AtcRenderer::resetVideoSync()
{
    firstVideoFrame_ = true;
    droppedFrameCount_ = 0;
}

void AtcRenderer::onVideoFrameRendered(__s64 ptsUs)
{
    currentPositionMs_ = ptsUs / 1000;
}

__s64 AtcRenderer::getPositionMs() const
{
    if (clock_ != NULL && useAudioMaster_)
        return clock_->getRealTimeUs() / 1000;
    return currentPositionMs_;
}
