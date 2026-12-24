/* Copyright Statement:
 *
 * This software/firmware and related documentation ("AutoChips Software") are
 * protected under relevant copyright laws. The information contained herein is
 * confidential and proprietary to AutoChips Inc. and/or its licensors. Without
 * the prior written permission of AutoChips inc. and/or its licensors, any
 * reproduction, modification, use or disclosure of AutoChips Software, and
 * information contained herein, in whole or in part, shall be strictly
 * prohibited.
 *
 * AutoChips Inc. (C) 2016. All rights reserved.
 *
 * BY OPENING THIS FILE, RECEIVER HEREBY UNEQUIVOCALLY ACKNOWLEDGES AND AGREES
 * THAT THE SOFTWARE/FIRMWARE AND ITS DOCUMENTATIONS ("AUTOCHIPS SOFTWARE")
 * RECEIVED FROM AUTOCHIPS AND/OR ITS REPRESENTATIVES ARE PROVIDED TO RECEIVER
 * ON AN "AS-IS" BASIS ONLY. AUTOCHIPS EXPRESSLY DISCLAIMS ANY AND ALL
 * WARRANTIES, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE OR
 * NONINFRINGEMENT. NEITHER DOES AUTOCHIPS PROVIDE ANY WARRANTY WHATSOEVER WITH
 * RESPECT TO THE SOFTWARE OF ANY THIRD PARTY WHICH MAY BE USED BY,
 * INCORPORATED IN, OR SUPPLIED WITH THE AUTOCHIPS SOFTWARE, AND RECEIVER AGREES
 * TO LOOK ONLY TO SUCH THIRD PARTY FOR ANY WARRANTY CLAIM RELATING THERETO.
 * RECEIVER EXPRESSLY ACKNOWLEDGES THAT IT IS RECEIVER'S SOLE RESPONSIBILITY TO
 * OBTAIN FROM ANY THIRD PARTY ALL PROPER LICENSES CONTAINED IN AUTOCHIPS
 * SOFTWARE. AUTOCHIPS SHALL ALSO NOT BE RESPONSIBLE FOR ANY AUTOCHIPS SOFTWARE
 * RELEASES MADE TO RECEIVER'S SPECIFICATION OR TO CONFORM TO A PARTICULAR
 * STANDARD OR OPEN FORUM. RECEIVER'S SOLE AND EXCLUSIVE REMEDY AND AUTOCHIPS'S
 * ENTIRE AND CUMULATIVE LIABILITY WITH RESPECT TO THE AUTOCHIPS SOFTWARE
 * RELEASED HEREUNDER WILL BE, AT AUTOCHIPS'S OPTION, TO REVISE OR REPLACE THE
 * AUTOCHIPS SOFTWARE AT ISSUE, OR REFUND ANY SOFTWARE LICENSE FEES OR SERVICE
 * CHARGE PAID BY RECEIVER TO AUTOCHIPS FOR SUCH AUTOCHIPS SOFTWARE AT ISSUE.
 */

#include <linux/types.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <errno.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include <stdio.h>
#include <atcsurface.h>
#include <linux/fb.h>
#include "async_queue.h"
#include "avcodec.h"
#include "AMessage.h"
#include "atcmediaplayer.h"
#include "atcplayerdecoder.h"
#include "atcplayerrenderer.h"
#include "atcstctimesource.h"
#include "atcaudiocodechelper.h"
#include "atctimesource.h"

#include "mm_log.h"
#ifdef LOG_TAG
#undef LOG_TAG
#endif
#define LOG_TAG "[MM][MP][PLAYER]"

#define PRINT_DEBUG(format, arg...)  MMLOG_DEBUG(LOG_MOD_DT, format, ##arg)
#define PRINT_TRACE(format, arg...)  MMLOG_TRACE(LOG_MOD_DT, format, ##arg)
#define PRINT_INFO(format, arg...)   MMLOG_INFO(LOG_MOD_DT, format, ##arg)
#define PRINT_ERROR(format, arg...)  MMLOG_ERROR(LOG_MOD_DT, format, ##arg)

#define FRAME_WIDTH 800
#define FRAME_HEIGHT 480
#define SEEK_FIRST_AU_TIMEOUT_MS 2000
#define SEEK_READER_EXIT_TIMEOUT_MS 100
/* Consecutive chunk-error retries that land on the same position before giving up.
   NuPlayer has no such cap: it relies on AVDmx_GetTimeAfterErrData eventually failing
   and falling back to the file duration, which yields a real EOS. Keep a bound here
   so a demuxer that keeps resolving the same position cannot livelock playback. */
#define CHUNK_ERROR_MAX_STALL_RETRY 3

static int makeTimedWaitAbsTime(struct timespec *ts, int timeoutMs)
{
    if (ts == NULL || timeoutMs <= 0)
        return -1;

    clock_gettime(CLOCK_REALTIME, ts);
    ts->tv_sec += timeoutMs / 1000;
    ts->tv_nsec += (timeoutMs % 1000) * 1000000;
    if (ts->tv_nsec >= 1000000000) {
        ts->tv_sec++;
        ts->tv_nsec -= 1000000000;
    }
    return 0;
}

bool MediaPlayer::audio_decoder_init(const char *mime, bool hasVideo,
                                           void *decInfo, __u32 decInfoLen)
{
    PRINT_INFO("mime:%s hasVideo:%d, decInfo:%p, decInfoLen:%d", mime, hasVideo, decInfo, decInfoLen);

    if (audioDecoder_ == NULL) {
        audioDecoder_ = new AtcAudioDecoder();
        if (audioDecoder_ == NULL)
            return false;
        audioDecoder_->setNotifyHandler(notifyHandler_);
    }

    return audioDecoder_->configure(&audioDecoderCtx, mime, hasVideo, decInfo, decInfoLen);
}

void MediaPlayer::audio_decoder_deinit()
{
    if (audioDecoder_ != NULL)
        audioDecoder_->release();
}

bool MediaPlayer::startSourceTrack(bool audio)
{
    size_t index = audio ? audioTrackIndex_ : videoTrackIndex_;
    if (extractor_ == NULL || index == (size_t)-1)
        return false;
    PRINT_INFO("startSourceTrack:%d\n", audio);
    return extractor_->selectTrack(index);
}

void MediaPlayer::stopSourceTrack(bool audio)
{
    size_t index = audio ? audioTrackIndex_ : videoTrackIndex_;
    if (extractor_ == NULL || index == (size_t)-1)
        return;
    PRINT_INFO("stopSourceTrack:%d\n", audio);
    extractor_->unselectTrack(index);
}

#if 0
int writeseekpacketdumpfile(const char *pattern, __u32 generation, __u32 index, __s64 pts, void *data, __u32 len)
{
    char filename[256];
    FILE *fp = NULL;
    size_t WriteBytes = 0;

    if (pattern == NULL || data == NULL || len == 0)
        return -1;

    snprintf(filename, sizeof(filename), pattern, generation, index, pts, len);
    fp = fopen(filename, "wb");
    if (fp == NULL) {
        PRINT_ERROR("Open File Failed, %s.\r\n", strerror(errno));
        return -1;
    }

    WriteBytes = fwrite(data, len, 1, fp);
    if (WriteBytes != 1) {
        PRINT_ERROR("Write File Failed, %s.\r\n", strerror(errno));
        fclose(fp);
        return -1;
    }

    fclose(fp);
    return 0;
}

int writedumpfile(char * filename, void * data, __u32 len)
{
    FILE *fp = NULL;
    size_t WriteBytes = 0;

    if (NULL == data)
    {
        return -1;
    }
    else
    {
        fp = fopen(filename , "a+");
        if (NULL == fp)
        {
            PRINT_ERROR("Open File Failed, %s.92\r\n", strerror(errno));
            return -1;
        }
        else
        {
            WriteBytes = fwrite(data, len, 1, fp);
            if(WriteBytes != 1)
            {
                PRINT_ERROR("Write File Failed, %s.\r\n", strerror(errno));
                fclose(fp);
                return -1;
            }
            else
            {
                fclose(fp);
                return 0;
            }
        }
    }
}
#endif

struct ReaderRuntimeState {
    pthread_t thread;
    bool started;
    bool stopRequested;
    bool exited;
    bool eos;
};

void MediaPlayer::initReaderRuntimeState(ReaderRuntimeState *state, bool eos)
{
    if (state == NULL)
        return;

    state->thread = 0;
    state->started = false;
    state->stopRequested = false;
    state->exited = true;
    state->eos = eos;
}

void MediaPlayer::requestReadersStopForSeek(ReaderRuntimeState *videoReader, ReaderRuntimeState *audioReader)
{
    if (videoReader == NULL || audioReader == NULL)
        return;

    pthread_mutex_lock(&mutex_);
    videoReader->stopRequested = videoReader->started;
    audioReader->stopRequested = audioReader->started;
    pthread_cond_broadcast(&cond_);
    pthread_mutex_unlock(&mutex_);
}

bool MediaPlayer::waitReadersExitForSeek(ReaderRuntimeState *videoReader, ReaderRuntimeState *audioReader)
{
    struct timespec readerExitTime;

    if (videoReader == NULL || audioReader == NULL)
        return false;

    makeTimedWaitAbsTime(&readerExitTime, SEEK_READER_EXIT_TIMEOUT_MS);
    pthread_mutex_lock(&mutex_);
    while (((videoReader->started && !videoReader->exited) || (audioReader->started && !audioReader->exited)) &&
        !exitThreads_) {
        if (pthread_cond_timedwait(&cond_, &mutex_, &readerExitTime) != 0)
            break;
    }
    bool needStopSourceBeforeJoin = (videoReader->started && !videoReader->exited) ||
        (audioReader->started && !audioReader->exited);
    pthread_mutex_unlock(&mutex_);

    return needStopSourceBeforeJoin;
}

void MediaPlayer::stopSourceTracksForSeek(bool hasVideo, bool hasAudio)
{
    if (hasVideo)
        stopSourceTrack(false);
    if (hasAudio)
        stopSourceTrack(true);
}

void MediaPlayer::restartSourceTracksForSeek(bool hasVideo, bool hasAudio)
{
    if (hasVideo)
        startSourceTrack(false);
    if (hasAudio)
        startSourceTrack(true);
}

void MediaPlayer::resetReaderStateAfterSeek(bool hasVideo, bool hasAudio, ReaderRuntimeState *videoReader,
    ReaderRuntimeState *audioReader, VideoReaderCtx *videoCtx, AudioReaderCtx *audioCtx)
{
    if (videoReader != NULL) {
        videoReader->stopRequested = false;
        videoReader->eos = !hasVideo;
    }
    if (audioReader != NULL) {
        audioReader->stopRequested = false;
        audioReader->eos = !hasAudio;
    }
    if (videoCtx != NULL)
        videoCtx->lastPts = 0;
    if (audioCtx != NULL)
        audioCtx->lastPts = 0;
}

void MediaPlayer::restartVideoDecoderForSeek()
{
    if (videoDecoder_ == NULL)
        return;

    videoDecoder_->flush();

    if (renderer_ != NULL)
        renderer_->resetVideoSync();
    if (!videoDecoder_->start())
        PRINT_ERROR("video codec restart after seek failed");
}

void MediaPlayer::waitVideoSeekFirstAu(bool hasVideo, const ReaderRuntimeState *videoReader, __s64 seekTargetUs)
{
    struct timespec seekWaitTime;

    if (videoReader == NULL)
        return;

    PRINT_TRACE("waitVideoSeekFirstAu start\n");

    pthread_mutex_lock(&mutex_);
    if (hasVideo && videoReader->started)
        seekVideoPending_ = true;
    pthread_cond_broadcast(&cond_);
    makeTimedWaitAbsTime(&seekWaitTime, SEEK_FIRST_AU_TIMEOUT_MS);
    while (seekInProgress_ && hasVideo && !seekVideoDone_ && !exitThreads_) {
        if (pthread_cond_timedwait(&cond_, &mutex_, &seekWaitTime) != 0) {
            seekVideoDone_ = true;
            seekBaseUs_ = seekTargetUs;
            seekVideoFirstPtsUs_ = seekTargetUs;
            PRINT_ERROR("wait video seek first au timeout, fallback to target pts:%lld ms", seekTargetUs / 1000);
            break;
        }
    }
    PRINT_TRACE("waitVideoSeekFirstAu done\n");
    pthread_mutex_unlock(&mutex_);
}

void MediaPlayer::waitAudioSeekFirstAu(bool hasAudio)
{
    PRINT_TRACE("waitAudioSeekFirstAu start\n");
    struct timespec seekWaitTime;

    pthread_mutex_lock(&mutex_);
    pthread_cond_broadcast(&cond_);
    makeTimedWaitAbsTime(&seekWaitTime, SEEK_FIRST_AU_TIMEOUT_MS);
    while (seekInProgress_ && hasAudio && !seekAudioDone_ && !exitThreads_) {
        if (pthread_cond_timedwait(&cond_, &mutex_, &seekWaitTime) != 0) {
            seekAudioDone_ = true;
            PRINT_ERROR("wait audio seek first au timeout, fallback to base pts:%lld ms", seekBaseUs_ / 1000);
            break;
        }
    }
    PRINT_TRACE("waitAudioSeekFirstAu done\n");
    pthread_mutex_unlock(&mutex_);
}

void *MediaPlayer::parserThreadEntry(void *args) {
    auto* pMediaplayer = static_cast<MediaPlayer *>(args);
    pMediaplayer->parserThreadFunc();
    return NULL;
}

MediaPlayer::MediaPlayer()
    : state_(Stopped), exitThreads_(false), seekRequested_(false), extractor_(new AtcExtractor()),
      renderer_(new AtcRenderer()), videoDecoder_(new AtcVideoDecoder()),
      audioDecoder_(new AtcAudioDecoder()), m_playState(StoppedState),
      m_stateCallback(nullptr), m_infoCallback(nullptr), m_errorCallback(nullptr),
      m_callbackUserData(nullptr), m_infoCallbackUserData(nullptr), m_errorCallbackUserData(nullptr),
      notifyLooper_(NULL), notifyHandler_(NULL),
      currentPositionMs_(0), parserThread_(0)
{
    video_surface = NULL;
    hasVideo = false;
    videoDecoderReady_ = false;
    videoMime_.clear();
    videoTrackIndex_ = (size_t)-1;
    audioTrackIndex_ = (size_t)-1;
    durationUs_ = 0;
    videoWidth_ = FRAME_WIDTH;
    videoHeight_ = FRAME_HEIGHT;
    frameRate_ = 0;
    composeAu_ = 0;
    mediaCapabilities_ = 0;
    seekRequested_ = false;
    seekPositionMs_ = 0;
    seekMode_ = 0;
    seekInProgress_ = false;
    pendingInitialSeek_ = false;
    seekVideoPending_ = false;
    seekAudioPending_ = false;
    seekClockStartPending_ = false;
    seekVideoDone_ = false;
    seekAudioDone_ = false;
    seekGeneration_ = 0;
    seekTargetUs_ = 0;
    seekBaseUs_ = 0;
    seekVideoFirstPtsUs_ = 0;
    chunkErrorRetryCount_ = 0;
    chunkErrorLastPtsUs_ = -1;
    memset(&audioDecoderCtx, 0x00, sizeof(audioDecoderCtx));
    videoStreamError_ = false;
    audioStreamError_ = false;
    videoStreamEverErrored_ = false;
    audioStreamEverErrored_ = false;

    pthread_mutex_init(&mutex_, NULL);
    pthread_cond_init(&cond_, NULL);
    notifyLooper_ = ALooper::create("mp-notify");
    if (notifyLooper_ != NULL) {
        notifyLooper_->start();
        notifyHandler_ = new NotifyHandler(notifyLooper_, this);
        videoDecoder_->setNotifyHandler(notifyHandler_);
        audioDecoder_->setNotifyHandler(notifyHandler_);
    }
}

MediaPlayer::~MediaPlayer() {
    PRINT_TRACE("destruct mediaplayer\n");

    pthread_mutex_lock(&mutex_);
    exitThreads_ = true;
    if (audioDecoder_ != NULL)
        audioDecoder_->setStopRequested(true);
    if (videoDecoder_ != NULL)
        videoDecoder_->setStopRequested(true);
    pthread_cond_broadcast(&cond_);
    pthread_mutex_unlock(&mutex_);

    joinThreads();

    if (notifyLooper_ != NULL) {
        notifyLooper_->stop(true);
        delete notifyLooper_;
        notifyLooper_ = NULL;
    }
    if (notifyHandler_ != NULL) {
        delete notifyHandler_;
        notifyHandler_ = NULL;
    }
    pthread_mutex_destroy(&mutex_);
    pthread_cond_destroy(&cond_);

    if (videoDecoder_ != NULL) {
        videoDecoder_->release();
        delete videoDecoder_;
        videoDecoder_ = NULL;
        videoDecoderReady_ = false;
    }
    PRINT_TRACE("destruct videoDecoder_\n");
    if (audioDecoder_ != NULL) {
        audioDecoder_->release();
        delete audioDecoder_;
        audioDecoder_ = NULL;
    }
    PRINT_TRACE("destruct audioDecoder_\n");

    video_surface = NULL;

    if (extractor_ != NULL) {
        extractor_->disconnect();
        delete extractor_;
        extractor_ = NULL;
    }
    PRINT_TRACE("destruct extractor_\n");
    if (renderer_ != NULL)
        renderer_->releaseClock();
    if (renderer_ != NULL) {
        delete renderer_;
        renderer_ = NULL;
    }
    PRINT_TRACE("destruct mediaplayer done\n");
}

bool MediaPlayer::updateVideoStreamInfo(const AtcExtTrackMeta *videoMeta)
{
    hasVideo = false;
    videoMime_.clear();
    videoWidth_ = FRAME_WIDTH;
    videoHeight_ = FRAME_HEIGHT;

    if (videoMeta == NULL || videoMeta->mime[0] == '\0')
        return false;

    hasVideo = true;
    videoMime_ = videoMeta->mime;
    if (videoMeta->videoWidth > 0)
        videoWidth_ = videoMeta->videoWidth;
    if (videoMeta->videoHeight > 0)
        videoHeight_ = videoMeta->videoHeight;
    if (videoMeta->videoFrameRate > 0)
        frameRate_ = videoMeta->videoFrameRate;

	composeAu_ = videoMeta->needComposeAU;

    PRINT_INFO("video stream found, mime:%s, width:%d, height:%d, frameRate_:%d, composeAu_:%d\n",
        videoMime_.c_str(), videoWidth_, videoHeight_, frameRate_, composeAu_);
    return true;
}

void MediaPlayer::updateMediaCapabilities(const AtcExtFileMeta *fileMeta)
{
    if (fileMeta == NULL || extractor_ == NULL)
        return;

    __u32 capabilities = fileMeta->capabilities;

    if (mediaCapabilities_ != capabilities) {
        mediaCapabilities_ = capabilities;
        //notifyInfo(CapabilitiesChanged, static_cast<int>(mediaCapabilities_));
    }

    checkMediaCapabilities();
}

void MediaPlayer::checkMediaCapabilities()
{
    if (mediaCapabilities_ & ATC_EXT_CAP_FILE_SEEK_UNSUPPORT)
        notifyInfo(FileSeekNotSupported, CodeFileSeekNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_VIDEO_RESOLUTION_UNSUPPORT)
        PRINT_ERROR("video resolution not supported, extra:%d\r\n", VideoResolutionNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_VIDEO_BITRATE_UNSUPPORT)
        PRINT_ERROR("video bitrate not supported, extra:%d\r\n", VideoBitrateNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_VIDEO_FRAMERATE_UNSUPPORT)
        PRINT_ERROR("video framerate not supported, extra:%d\r\n", VideoFramerateNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_VIDEO_CODEC_UNSUPPORT)
        PRINT_ERROR("video codec not supported, extra:%d\r\n", VideoCodecNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_VIDEO_PROFILE_UNSUPPORT)
        PRINT_ERROR("video profile/level not supported, extra:%d\r\n", VideoProfilelevelNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_VIDEO_PREPARSER_UNSUPPORT)
        PRINT_ERROR("video preparser not supported, extra:%d\r\n", VideoPreparserNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_AUDIO_BITRATE_UNSUPPORT)
        PRINT_ERROR("audio bitrate not supported, extra:%d\r\n", AudioBitRateNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_AUDIO_SAMPLERATE_UNSUPPORT)
        PRINT_ERROR("audio samplerate not supported, extra:%d\r\n", AudioSamplerateNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_AUDIO_CODEC_UNSUPPORT)
        PRINT_ERROR("audio codec not supported, extra:%d\r\n", AudioCodecNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_AUDIO_PROFILE_UNSUPPORT)
        PRINT_ERROR("audio profile/level not supported, extra:%d\r\n", AudioProfilelevelNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_AUDIO_CHANNELCNT_UNSUPPORT)
        PRINT_ERROR("audio channel count not supported, extra:%d\r\n", AudioChannelcntNotSupported);
    if (mediaCapabilities_ & ATC_EXT_CAP_AUDIO_PREPARSER_UNSUPPORT)
        PRINT_ERROR("audio preparser not supported, extra:%d\r\n", AudioPreparserNotSupported);
}

bool MediaPlayer::prepareVideoDecoder()
{
    if (!hasVideo) {
        return true;
    }

    if (videoDecoderReady_) {
        return true;
    }

    if (video_surface == NULL) {
        PRINT_ERROR("prepareVideoDecoder failed, video surface is null\r\n");
        return false;
    }

    if (videoDecoder_ == NULL) {
        videoDecoder_ = new AtcVideoDecoder();
        if (videoDecoder_ == NULL) {
            PRINT_ERROR("prepareVideoDecoder failed, create decoder failed\r\n");
            return false;
        }
        videoDecoder_->setNotifyHandler(notifyHandler_);
    }

    if (!videoDecoder_->configure(videoMime_, videoWidth_, videoHeight_, 
    frameRate_, composeAu_, video_surface, renderer_->clock())) {
        PRINT_ERROR("prepareVideoDecoder failed, configure decoder failed\r\n");
        return false;
    }

    if (!videoDecoder_->start()) {
        PRINT_ERROR("prepareVideoDecoder failed, start decoder failed\r\n");
        videoDecoder_->release();
        return false;
    }

    videoDecoderReady_ = true;
    return true;
}

void MediaPlayer::sendVideoCsdIfNeeded(const AtcExtTrackMeta *videoMeta)
{
    if (videoMeta == NULL || !hasVideo || !videoDecoderReady_)
        return;

    if (videoMeta->csdData == NULL || videoMeta->csdLen == 0) {
        PRINT_INFO("video csd not found");
        return;
    }

    PRINT_INFO("send video csd, size:%u", videoMeta->csdLen);
    bool ret = videoDecoder_->queueInputBuffer((__u8 *)videoMeta->csdData, videoMeta->csdLen, 0, true);
    if (!ret)
        PRINT_ERROR("csd queue fail\r\n");
}

bool MediaPlayer::setup()
{
    /* Per-song state reset. The upper layer reuses the same MediaPlayer
       across clips without destructing/reconstructing it, so per-song
       state that is only initialized in the constructor must be reset
       here. Resource release (decoders/extractor) is handled by
       reset()/openUri() on demand. */
    pthread_mutex_lock(&mutex_);
    hasVideo = false;
    videoMime_.clear();
    videoWidth_ = FRAME_WIDTH;
    videoHeight_ = FRAME_HEIGHT;
    frameRate_ = 0;
    composeAu_ = 0;
    videoTrackIndex_ = (size_t)-1;
    audioTrackIndex_ = (size_t)-1;
    durationUs_ = 0;
    currentPositionMs_ = 0;
    mediaCapabilities_ = 0;
    seekRequested_ = false;
    seekInProgress_ = false;
    pendingInitialSeek_ = false;
    seekPositionMs_ = 0;
    seekMode_ = 0;
    seekGeneration_ = 0;
    seekTargetUs_ = 0;
    seekBaseUs_ = 0;
    seekVideoFirstPtsUs_ = 0;
    seekVideoPending_ = false;
    seekAudioPending_ = false;
    seekVideoDone_ = false;
    seekAudioDone_ = false;
    seekClockStartPending_ = false;
    videoStreamError_ = false;
    audioStreamError_ = false;
    videoStreamEverErrored_ = false;
    audioStreamEverErrored_ = false;
    exitThreads_ = false;
    filepath_.clear();
    memset(&audioDecoderCtx, 0x00, sizeof(audioDecoderCtx));
    pthread_mutex_unlock(&mutex_);
    return true;
}


bool
MediaPlayer::setVideoSurface(void *surface)
{
    if (renderer_ == NULL)
        return false;

    if (!renderer_->setVideoSurface(surface))
        return false;

    video_surface = renderer_->surface();
    return true;
}

bool MediaPlayer::openUri(const char *uri)
{
    if (uri == NULL || uri[0] == '\0') {
        PRINT_ERROR("openUri invalid uri\r\n");
        return false;
    }

    if (extractor_ == NULL)
        extractor_ = new AtcExtractor();

    if (!extractor_->setDataSource(uri)) {
        hasVideo = false;
        return false;
    }

    AtcExtFileMeta fileMeta = {};
    extractor_->getFileMetaData(&fileMeta);
    durationUs_ = fileMeta.durationUs;

    videoTrackIndex_ = (size_t)-1;
    audioTrackIndex_ = (size_t)-1;
    for (size_t i = 0; i < extractor_->countTracks(); i++) {
        AtcExtTrackMeta meta = {};
        if (!extractor_->getTrackFormat(i, &meta))
            continue;
        if (meta.trackType == ATC_EXT_TRACK_VIDEO && videoTrackIndex_ == (size_t)-1)
            videoTrackIndex_ = i;
        else if (meta.trackType == ATC_EXT_TRACK_AUDIO && audioTrackIndex_ == (size_t)-1)
            audioTrackIndex_ = i;
    }

    if (videoTrackIndex_ != (size_t)-1) {
        AtcExtTrackMeta videoMeta = {};
        extractor_->getTrackFormat(videoTrackIndex_, &videoMeta);
        updateVideoStreamInfo(&videoMeta);
    } else {
        hasVideo = false;
    }

    mediaCapabilities_ = fileMeta.capabilities;
    updateMediaCapabilities(&fileMeta);

    if (mediaCapabilities_ & ATC_EXT_CAP_VIDEO_RESOLUTION_UNSUPPORT) {
        PRINT_INFO("video resolution unsupported, treat as no video\n");
        hasVideo = false;
        videoTrackIndex_ = (size_t)-1;
    }

    filepath_ = uri;
    return true;
}

void MediaPlayer::play() {
    pthread_mutex_lock(&mutex_);
    if (state_ == Playing || state_ == Error) {
        pthread_mutex_unlock(&mutex_);
        return;
    }
    if (hasVideo && videoDecoder_ == NULL) {
        PRINT_ERROR("Fail for codec is not set!\r\n");
    }

    switch (state_) {
    case Stopped:
        exitThreads_ = false;
        if (audioDecoder_ != NULL)
            audioDecoder_->setStopRequested(false);
        if (!startThreads()) {
            PRINT_ERROR("startThreads failed, stay in Stopped state\r\n");
            state_ = Error;
            notifyStateChanged(ErrorState);
            break;
        }
        state_ = Playing;
        if (pendingInitialSeek_) {
            PRINT_INFO("Trigger pending initial seek to %f ms\r\n", seekPositionMs_);
            pendingInitialSeek_ = false;
            seekRequested_ = true;
        }
        notifyStateChanged(PlayingState);
        pthread_cond_broadcast(&cond_);
        break;
    case Paused:
        PRINT_INFO("Playback resume");
        if(hasVideo && videoDecoder_)
            videoDecoder_->resume();
        if (!seekRequested_ && !seekInProgress_ && renderer_ != NULL)
            renderer_->startClock();
        state_ = Playing;
        notifyStateChanged(PlayingState);
        pthread_cond_broadcast(&cond_);
        break;
    case Playing:
        PRINT_DEBUG("Already in playing state\r\n");
        break;
    default:
        break;
    }

    pthread_mutex_unlock(&mutex_);
    PRINT_INFO("Play exit\n");
}

void MediaPlayer::pause() {
    pthread_mutex_lock(&mutex_);
    if (state_ == Paused) {
        pthread_mutex_unlock(&mutex_);
        return;
    }

    if (state_ != Playing) {
        pthread_mutex_unlock(&mutex_);
        return;
    }

    state_ = Paused;
    notifyStateChanged(PausedState);
    if (renderer_ != NULL)
        renderer_->pauseClock();
    if(hasVideo && videoDecoder_)
        videoDecoder_->pause();
    pthread_cond_broadcast(&cond_);
    PRINT_INFO("Playback paused");
    pthread_mutex_unlock(&mutex_);
}

void MediaPlayer::resume() {
    pthread_mutex_lock(&mutex_);
    if (state_ != Paused) {
        pthread_mutex_unlock(&mutex_);
        return;
    }

    PRINT_INFO("Playback resume");
    if(hasVideo && videoDecoder_)
        videoDecoder_->resume();
    if (!seekRequested_ && !seekInProgress_ && renderer_ != NULL)
        renderer_->startClock();
    state_ = Playing;
    notifyStateChanged(PlayingState);
    pthread_cond_broadcast(&cond_);
    pthread_mutex_unlock(&mutex_);
}

void MediaPlayer::stop() {
    PRINT_TRACE("stop mediaplayer\n");
    pthread_mutex_lock(&mutex_);
    if (state_ == Stopped) {
        pthread_mutex_unlock(&mutex_);
        if (videoDecoderReady_) {
            videoDecoder_->stop();
            videoDecoderReady_ = false;
        }
        PRINT_INFO("stop: early-return (already Stopped)");
        return;
    }
    if (state_ == Paused) {
        /* do nothing special */
    }
    exitThreads_ = true;
    if (audioDecoder_ != NULL)
        audioDecoder_->setStopRequested(true);
    pthread_cond_broadcast(&cond_);
    pthread_mutex_unlock(&mutex_);

    PRINT_INFO("stop: before joinThreads()");
    joinThreads();
    PRINT_INFO("stop: after joinThreads()");

    pthread_mutex_lock(&mutex_);
    pendingInitialSeek_ = false;
    seekRequested_ = false;
    if(hasVideo && videoDecoder_) {
        videoDecoder_->stop();
        videoDecoderReady_ = false;
    }
    state_ = Stopped;
    notifyStateChanged(StoppedState);
    pthread_mutex_unlock(&mutex_);
    PRINT_INFO("Playback stopped");
}

void MediaPlayer::reset() {
    PRINT_TRACE("reset mediaplayer\n");
    pthread_mutex_lock(&mutex_);
    if (state_ != Stopped) {
        exitThreads_ = true;
        if (audioDecoder_ != NULL)
            audioDecoder_->setStopRequested(true);

        pthread_cond_broadcast(&cond_);
        pthread_mutex_unlock(&mutex_);

        joinThreads();

        pthread_mutex_lock(&mutex_);
    }
    state_ = Stopped;
    notifyStateChanged(StoppedState);
    pendingInitialSeek_ = false;
    seekRequested_ = false;
    seekInProgress_ = false;
    if(hasVideo && videoDecoder_) {
        videoDecoder_->stop();
        videoDecoderReady_ = false;
    }
    pthread_mutex_unlock(&mutex_);

    /* Release playback component resources (extractor / decoders) so that the
       upper layer can play the next clip without destructing and reconstructing
       the MediaPlayer. openUri()/prepareVideoDecoder()/audio_decoder_init()
       will recreate them on demand when extractor_/videoDecoder_/audioDecoder_
       are NULL. The renderer (holding the video surface) and the notify
       looper/handler are preserved across reset. */
    if (videoDecoder_ != NULL) {
        videoDecoder_->release();
        delete videoDecoder_;
        videoDecoder_ = NULL;
        videoDecoderReady_ = false;
    }
    PRINT_TRACE("reset videoDecoder_ done\n");
    if (audioDecoder_ != NULL) {
        audioDecoder_->release();
        delete audioDecoder_;
        audioDecoder_ = NULL;
    }
    PRINT_TRACE("reset audioDecoder_ done\n");
    if (extractor_ != NULL) {
        extractor_->disconnect();
        delete extractor_;
        extractor_ = NULL;
    }
    PRINT_TRACE("reset extractor_ done\n");
    if (renderer_ != NULL)
        renderer_->releaseClock();

    pthread_mutex_lock(&mutex_);
    memset(&audioDecoderCtx, 0x00, sizeof(audioDecoderCtx));
    hasVideo = false;
    videoMime_.clear();
    videoWidth_ = FRAME_WIDTH;
    videoHeight_ = FRAME_HEIGHT;
    frameRate_ = 0;
    composeAu_ = 0;
    videoTrackIndex_ = (size_t)-1;
    audioTrackIndex_ = (size_t)-1;
    durationUs_ = 0;
    currentPositionMs_ = 0;
    mediaCapabilities_ = 0;
    seekPositionMs_ = 0;
    seekMode_ = 0;
    seekGeneration_ = 0;
    seekTargetUs_ = 0;
    seekBaseUs_ = 0;
    seekVideoFirstPtsUs_ = 0;
    seekVideoPending_ = false;
    seekAudioPending_ = false;
    seekVideoDone_ = false;
    seekAudioDone_ = false;
    seekClockStartPending_ = false;
    videoStreamError_ = false;
    audioStreamError_ = false;
    videoStreamEverErrored_ = false;
    audioStreamEverErrored_ = false;
    exitThreads_ = false;
    filepath_.clear();
    PRINT_INFO("Playback stopped");
    PRINT_TRACE(" -- reset done\r\n");
    pthread_mutex_unlock(&mutex_);
}

void MediaPlayer::seek(double positionMs, int mode) {
    pthread_mutex_lock(&mutex_);
    if (state_ == Error) {
        PRINT_ERROR("seek not allowed in Error state\r\n");
        pthread_mutex_unlock(&mutex_);
        return;
    }
    if (state_ == Stopped) {
        PRINT_INFO("Seek in Stopped state, pending initial seek to %f ms\r\n", positionMs);
        seekPositionMs_ = positionMs;
        seekMode_ = mode;
        pendingInitialSeek_ = true;
        pthread_mutex_unlock(&mutex_);
        return;
    }
    seekPositionMs_ = positionMs;
    seekMode_ = mode;
    seekRequested_ = true;
    pthread_cond_broadcast(&cond_);
    PRINT_INFO("Seek requested to: %f ms, mode:%d", positionMs, mode);
    pthread_mutex_unlock(&mutex_);
}

/* Ask the parser thread to recover from an error chunk by seeking to -2, which the
   extractor resolves via AVDmx_GetTimeAfterErrData. Callers must have drained their
   decoder first: NuPlayer only issues seekToAsync(-2) once Renderer::kWhatEOS reports
   the buffered data has been rendered, and this mirrors that ordering.
   Returns false when the retry is refused, in which case the caller should let the
   track end normally so playback can complete. */
bool MediaPlayer::requestChunkErrorRetry() {
    pthread_mutex_lock(&mutex_);
    bool ok = false;
    if (state_ == Error || state_ == Stopped || exitThreads_) {
        PRINT_INFO("chunk error retry skipped, state:%d, exitThreads:%d", state_, exitThreads_);
    } else if (videoStreamError_ || audioStreamError_) {
        /* Matches NuPlayer, which breaks out of the EOS handler when the decoder for
           that track already reported an error instead of seeking again. */
        PRINT_INFO("chunk error retry skipped, decoder in error state");
    } else if (chunkErrorRetryCount_ >= CHUNK_ERROR_MAX_STALL_RETRY) {
        PRINT_ERROR("chunk error retry stalled at pts:%lld ms, giving up after %d tries",
            chunkErrorLastPtsUs_ / 1000, chunkErrorRetryCount_);
    } else {
        chunkErrorRetryCount_++;
        seekPositionMs_ = -2;
        seekMode_ = 1;
        seekRequested_ = true;
        pthread_cond_broadcast(&cond_);
        ok = true;
        PRINT_INFO("chunk error retry requested, count:%d", chunkErrorRetryCount_);
    }
    pthread_mutex_unlock(&mutex_);
    return ok;
}

__s64 MediaPlayer::getPosition() {
    pthread_mutex_lock(&mutex_);
    __s64 pos = renderer_ != NULL ? renderer_->getPositionMs() : currentPositionMs_;
    currentPositionMs_ = pos;
    pthread_mutex_unlock(&mutex_);
    PRINT_INFO("pos: %lld", pos);
    return pos;
}

__s64 MediaPlayer::getDuration() {
    pthread_mutex_lock(&mutex_);
    __s64 duration = durationUs_;
    pthread_mutex_unlock(&mutex_);
    PRINT_INFO("duration: %lld", duration);
    return duration;
}

bool MediaPlayer::startThreads() {
    int err = pthread_create(&parserThread_, 0, parserThreadEntry, this);
    if (err != 0) {
        PRINT_ERROR(" fail in create thread\r\n");
        parserThread_ = 0;
        return false;
    }
    PRINT_INFO(" %s line %d -- pthread_create(m_hRenderThread: %ld)\r\n",
        __FUNCTION__, __LINE__, parserThread_);
    return true;
}

void MediaPlayer::joinThreads() {
    if (parserThread_ != 0)
    {
        PRINT_INFO(" %s line %d -- pthread_join(m_hRenderThread: %ld)\r\n",
            __FUNCTION__, __LINE__, parserThread_);
        pthread_join(parserThread_, NULL);
        PRINT_INFO(" %s line %d -- pthread_join(m_hRenderThread: %ld) done\r\n",
            __FUNCTION__, __LINE__, parserThread_);
    }
    parserThread_ = 0;
}

bool MediaPlayer::loadPlaybackStreams(AtcExtFileMeta *fileMeta, AtcExtTrackMeta *videoMeta,
    AtcExtTrackMeta *audioMeta, bool *hasAudio, bool *videoEos, bool *audioEos)
{
    if (extractor_ == NULL || fileMeta == NULL || videoMeta == NULL || audioMeta == NULL ||
        hasAudio == NULL || videoEos == NULL || audioEos == NULL)
        return false;

    *hasAudio = false;

    extractor_->getFileMetaData(fileMeta);
    durationUs_ = fileMeta->durationUs;

    if (fileMeta->hasVideo && videoTrackIndex_ != (size_t)-1) {
        extractor_->getTrackFormat(videoTrackIndex_, videoMeta);
        if (!hasVideo)
            updateVideoStreamInfo(videoMeta);
        if (hasVideo)
            *videoEos = false;
    } else {
        PRINT_ERROR("There is no video stream.\n");
        hasVideo = false;
    }

    PRINT_INFO("stream info, hasVideo:%d, hasAudio:%d\n", fileMeta->hasVideo, fileMeta->hasAudio);
    updateMediaCapabilities(fileMeta);

    if (fileMeta->hasAudio && audioTrackIndex_ != (size_t)-1) {
        extractor_->getTrackFormat(audioTrackIndex_, audioMeta);
        PRINT_INFO("audio stream mime:%s sampleRate:%u channels:%u bits:%u bitRate:%u",
            audioMeta->mime, audioMeta->audioSampleRate, audioMeta->audioChannelCount,
            audioMeta->audioBitsPerSample, audioMeta->audioBitRate);
        *hasAudio = true;
        *audioEos = false;
    } else if (!hasVideo) {
        PRINT_ERROR("There is no valid stream.\n");
        return false;
    }

    return true;
}

bool MediaPlayer::preparePlaybackDecoders(bool *hasAudio, bool *videoEos, bool *audioEos,
    bool *audioDecoderReady, const AtcExtTrackMeta *audioMeta)
{
    if (hasAudio == NULL || videoEos == NULL || audioEos == NULL ||
        audioDecoderReady == NULL || audioMeta == NULL)
        return false;

    if (renderer_ == NULL || !renderer_->prepareClock(*hasAudio))
        return false;
    currentPositionMs_ = 0;

    if (hasVideo && !prepareVideoDecoder()) {
        PRINT_ERROR("prepare video decoder failed\n");
        hasVideo = false;
        *videoEos = true;
    }

    if (*hasAudio) {
        const char *mime = audioMeta->mime;
        void *csdData = (void *)audioMeta->csdData;
        __u32 csdLen  = audioMeta->csdLen;

        audioDecoderCtx.has_video = hasVideo ? 1 : 0;
        pthread_mutex_init(&audioDecoderCtx.lock, NULL);

        PRINT_INFO("audio decoder mime:%s", mime);

        if (audio_decoder_init(mime, hasVideo, csdData, csdLen)) {
            *audioDecoderReady = true;
        } else {
            PRINT_ERROR("audio decoder init failed, continue video only\n");
            audio_decoder_deinit();
            pthread_mutex_destroy(&audioDecoderCtx.lock);
            memset(&audioDecoderCtx, 0, sizeof(audioDecoderCtx));
            *hasAudio = false;
            *audioEos = true;
            if (hasVideo) {
                if (renderer_ != NULL)
                    renderer_->prepareClock(false);
                currentPositionMs_ = 0;
            }
        }
    }

    return true;
}

bool MediaPlayer::startPlaybackTracks(const AtcExtTrackMeta *videoMeta, bool *hasAudio, bool *audioEos)
{
    if (hasAudio == NULL || audioEos == NULL)
        return false;

    if (hasVideo && !startSourceTrack(false))
        return false;

    if (*hasAudio && !startSourceTrack(true)) {
        *hasAudio = false;
        *audioEos = true;
    }

    if (hasVideo)
        sendVideoCsdIfNeeded(videoMeta);

    return true;
}

void MediaPlayer::seekAudioDecoderAfterVideo(__s64 seekTimeUs, bool seekResumeAfter, bool seekAlreadyPaused,
    bool *audioPausedByPlayer)
{
    if (audioPausedByPlayer == NULL)
        return;

    if (!audio_decoder_seek_with_flush(audioDecoder_, seekTimeUs, *audioPausedByPlayer, false)) {
        PRINT_ERROR("audio seek with flush failed");
        if (seekResumeAfter && !seekAlreadyPaused && audioDecoder_ != NULL && audioDecoder_->resume())
            *audioPausedByPlayer = false;
    } else {
        *audioPausedByPlayer = true;
    }
}

void MediaPlayer::finishSeekState(bool hasVideo, bool hasAudio, bool audioDecoderReady,
    bool *audioPausedByPlayer, bool *seekResumeAfter)
{
    if (audioPausedByPlayer == NULL || seekResumeAfter == NULL)
        return;

    pthread_mutex_lock(&mutex_);
    seekInProgress_ = false;
    seekVideoPending_ = false;
    seekAudioPending_ = false;
    if (renderer_ != NULL)
        renderer_->resetClock(seekBaseUs_);
    currentPositionMs_ = seekBaseUs_ / 1000;
    seekClockStartPending_ = false;
    *seekResumeAfter = *seekResumeAfter || state_ == Playing;
    if (*seekResumeAfter) {
        if (hasAudio) {
            if (*audioPausedByPlayer && audioDecoderReady && audioDecoder_ != NULL && audioDecoder_->resume())
                *audioPausedByPlayer = false;
            if (!*audioPausedByPlayer && renderer_ != NULL)
                renderer_->startClock();
        } else if (hasVideo) {
            seekClockStartPending_ = true;
        } else {
            if (renderer_ != NULL)
                renderer_->startClock();
        }
    }
    pthread_cond_broadcast(&cond_);
    pthread_mutex_unlock(&mutex_);
}

void MediaPlayer::stopAndJoinReaders(bool hasVideo, bool hasAudio,
    ReaderRuntimeState *videoReader, ReaderRuntimeState *audioReader,
    bool *videoInputQueueDisabledOnExit, bool stoppedByRequest,
    bool *completedNaturally)
{
    pthread_mutex_lock(&mutex_);
    exitThreads_ = true;
    if (audioDecoder_ != NULL)
        audioDecoder_->setStopRequested(true);
    if (videoDecoder_ != NULL)
        videoDecoder_->setStopRequested(true);
    pthread_cond_broadcast(&cond_);
    pthread_mutex_unlock(&mutex_);

    *videoInputQueueDisabledOnExit = false;
    if (hasVideo) {
        *videoInputQueueDisabledOnExit = true;
    }

    if (videoReader->started && videoDecoder_) {
        videoDecoder_->joinReader();
        videoReader->started = false;
    }
    if (audioReader->started && audioDecoder_) {
        audioDecoder_->joinReader();
        audioReader->started = false;
    }
    if (!stoppedByRequest && (((!hasVideo) || videoReader->eos) && ((!hasAudio) || audioReader->eos))) {
        *completedNaturally = true;
    }
}

void MediaPlayer::cleanupDecoderAndSource(bool *audioDecoderReady)
{
    if (audioDecoderReady && *audioDecoderReady) {
        audio_decoder_deinit();
        pthread_mutex_destroy(&audioDecoderCtx.lock);
        memset(&audioDecoderCtx, 0, sizeof(audioDecoderCtx));
        *audioDecoderReady = false;
    }
    PRINT_INFO("audio_decoder_deinit done\n");
    if (extractor_ != NULL)
        extractor_->disconnect();
    PRINT_INFO("source close done\n");
}

void MediaPlayer::parserThreadFunc() {
#if 0
    unlink(kVideoDumpFile);
    unlink(kAudioDumpFile);
#endif

    AtcExtFileMeta  fileMeta  = {};
    AtcExtTrackMeta videoMeta = {};
    AtcExtTrackMeta audioMeta = {};

    bool hasAudio = false;
    bool audioDecoderReady = false;
    bool audioPausedByPlayer = false;
    bool completedNaturally = false;
    bool stoppedByRequest = false;
    bool videoInputQueueDisabledOnExit = false;
    ReaderRuntimeState videoReader;
    ReaderRuntimeState audioReader;
    VideoReaderCtx videoCtx;
    AudioReaderCtx audioCtx;

    memset(&audioDecoderCtx, 0x00, sizeof(audioDecoderCtx));
    memset(&videoCtx, 0x00, sizeof(videoCtx));
    memset(&audioCtx, 0x00, sizeof(audioCtx));
    initReaderRuntimeState(&videoReader, true);
    initReaderRuntimeState(&audioReader, true);

    if (!loadPlaybackStreams(&fileMeta, &videoMeta, &audioMeta, &hasAudio,
            &videoReader.eos, &audioReader.eos))
        goto RUN_ERROR;

    if (!preparePlaybackDecoders(&hasAudio, &videoReader.eos, &audioReader.eos,
            &audioDecoderReady, &audioMeta))
        goto RUN_ERROR;

    if(!hasVideo && !hasAudio)
        goto RUN_ERROR;

    if (!startPlaybackTracks(&videoMeta, &hasAudio, &audioReader.eos))
        goto RUN_ERROR;

    pthread_mutex_lock(&mutex_);
    if (state_ == Playing && !exitThreads_ && renderer_ != NULL)
        renderer_->startClock();
    pthread_mutex_unlock(&mutex_);

    // Initialize video reader context
    videoCtx.player = this;
    videoCtx.extractor = extractor_;
    videoCtx.trackIndex = videoTrackIndex_;
    videoCtx.eos = &videoReader.eos;
    videoCtx.stopRequested = &videoReader.stopRequested;
    videoCtx.exited = &videoReader.exited;
    videoCtx.eosQueued = false;
    videoCtx.lastPts = 0;
    videoCtx.stateLock = &mutex_;

    // Initialize audio reader context
    audioCtx.player = this;
    audioCtx.extractor = extractor_;
    audioCtx.trackIndex = audioTrackIndex_;
    audioCtx.decoder = audioDecoder_;
    audioCtx.decoderReady = audioDecoderReady;
    audioCtx.eos = &audioReader.eos;
    audioCtx.stopRequested = &audioReader.stopRequested;
    audioCtx.exited = &audioReader.exited;
    audioCtx.eosQueued = false;
    audioCtx.lastPts = 0;
    audioCtx.stateLock = &mutex_;

    if (hasVideo && !videoDecoder_->startReader(&videoCtx))
        goto THREAD_EXIT;
    videoReader.started = hasVideo;
    videoReader.exited = !hasVideo;
    if (hasAudio && !audioDecoder_->startReader(&audioCtx))
        audioReader.eos = true;
    audioReader.started = hasAudio;
    audioReader.exited = !hasAudio;

    PRINT_INFO("state_ is %d,exitThreads_:%d,seekRequested_:%d\n", state_, exitThreads_,seekRequested_);
    do {
        bool doSeek = false;
        bool chunkErrorSeek = false;
        bool doAudioPause = false;
        bool doAudioResume = false;
        bool seekResumeAfter = false;
        bool seekAlreadyPaused = false;
        AtcExtSeekMode seekMode = ATC_EXT_SEEK_PREVIOUS_SYNC;
        __s64 seekTimeUs = 0;

        pthread_mutex_lock(&mutex_);
        if (exitThreads_) {
            stoppedByRequest = true;
            pthread_mutex_unlock(&mutex_);
            break;
        }
        while (state_ != Playing && !seekRequested_ && !exitThreads_
               && !videoStreamError_ && !audioStreamError_) {
            bool needAudioPause = audioDecoderReady && state_ == Paused && !audioPausedByPlayer;
            if (needAudioPause)
                break;
            pthread_cond_wait(&cond_, &mutex_);
        }
        if (exitThreads_) {
            stoppedByRequest = true;
            PRINT_INFO("play stoppedByRequest\n");
            pthread_mutex_unlock(&mutex_);
            break;
        }

        // Handle stream errors reported by decoders (DEC_ERR_OP_ERR_STREAM).
        // Stop only the errored stream; the other stream continues playing.
        // Follow the same stop sequence as seek: stop reader -> stop source -> join -> stop codec.
        // flush() is skipped because the codec is already in ERROR state after reportOmxError.
        bool needVideoStreamStop = videoStreamError_;
        bool needAudioStreamStop = audioStreamError_;
        if (needVideoStreamStop) {
            videoStreamError_ = false;
            hasVideo = false;
            videoReader.eos = true;
            videoReader.stopRequested = true;
            if (videoDecoder_)
                videoDecoder_->setStopRequested(true);
        }
        if (needAudioStreamStop) {
            audioStreamError_ = false;
            hasAudio = false;
            audioReader.eos = true;
            audioReader.stopRequested = true;
            audioDecoderReady = false;
            if (audioDecoder_)
                audioDecoder_->setStopRequested(true);
        }
        pthread_mutex_unlock(&mutex_);

        if (needVideoStreamStop) {
            stopSourceTrack(false);
            if (videoDecoder_ && videoReader.started) {
                videoDecoder_->joinReader();
                videoReader.started = false;
            }
            if (videoDecoder_)
                videoDecoder_->stop();
            PRINT_INFO("video stream stopped due to DEC_ERR_OP_ERR_STREAM");
        }
        if (needAudioStreamStop) {
            stopSourceTrack(true);
            if (audioDecoder_ && audioReader.started) {
                audioDecoder_->joinReader();
                audioReader.started = false;
            }
            if (audioDecoder_)
                audioDecoder_->stop();
            PRINT_INFO("audio stream stopped due to DEC_ERR_OP_ERR_STREAM");
        }

        pthread_mutex_lock(&mutex_);
        if (seekRequested_) {
            PRINT_INFO("receive seekRequested_\n");
            seekRequested_ = false;
            seekMode = (AtcExtSeekMode)seekMode_;
            if (seekPositionMs_ == -2) {
                seekTargetUs_ = -2;
                chunkErrorSeek = true;
            } else {
                seekTargetUs_ = seekPositionMs_ * 1000;
                chunkErrorRetryCount_ = 0;
                chunkErrorLastPtsUs_ = -1;
            }
            seekBaseUs_ = seekTargetUs_;
            seekVideoFirstPtsUs_ = seekTargetUs_;
            seekInProgress_ = true;
            seekGeneration_++;
            seekVideoPending_ = false;
            seekAudioPending_ = false;
            seekVideoDone_ = !hasVideo;
            seekAudioDone_ = !hasAudio;
            videoReader.eos = !hasVideo;
            audioReader.eos = !hasAudio;
            seekTimeUs = seekTargetUs_;
            seekResumeAfter = state_ == Playing;
            seekAlreadyPaused = audioPausedByPlayer;
            doSeek = true;
        } else if (audioDecoderReady && state_ == Paused && !audioPausedByPlayer) {
            doAudioPause = true;
        } else if (audioDecoderReady && state_ == Playing && audioPausedByPlayer) {
            doAudioResume = true;
        }
        if (!doSeek && !doAudioPause && !doAudioResume && (((!hasVideo) || videoReader.eos) && ((!hasAudio) || audioReader.eos))) {
            completedNaturally = true;
            PRINT_INFO("play completedNaturally\n");
            pthread_mutex_unlock(&mutex_);
            break;
        }
        pthread_mutex_unlock(&mutex_);

        if (doSeek) {
            PRINT_INFO("start seekRequested_\n");
            requestReadersStopForSeek(&videoReader, &audioReader);

            if (hasVideo && videoDecoder_) {
                videoDecoder_->flush();
                videoDecoder_->setStopRequested(true);
            }
            if (audioDecoderReady && audioDecoder_ != NULL) {
                audioDecoder_->flush();
                audioDecoder_->setStopRequested(true);
            }

            bool needStopSourceBeforeJoin = waitReadersExitForSeek(&videoReader, &audioReader);

            if (needStopSourceBeforeJoin)
                stopSourceTracksForSeek(hasVideo, hasAudio);

            // Join reader threads via decoder
            if (videoReader.started) {
                videoDecoder_->joinReader();
                videoReader.started = false;
            }
            if (audioReader.started) {
                audioDecoder_->joinReader();
                audioReader.started = false;
            }

            if (hasVideo && videoDecoder_)
                videoDecoder_->setStopRequested(false);
            if (audioDecoderReady && audioDecoder_ != NULL)
                audioDecoder_->setStopRequested(false);

            if (renderer_ != NULL)
                renderer_->pauseClock();

            pthread_mutex_lock(&mutex_);
            bool stopRequestedDuringSeek = exitThreads_;
            pthread_mutex_unlock(&mutex_);
            if (stopRequestedDuringSeek) {
                stoppedByRequest = true;
                goto THREAD_EXIT;
            }
            resetReaderStateAfterSeek(hasVideo, hasAudio, &videoReader, &audioReader, &videoCtx, &audioCtx);

            if (!needStopSourceBeforeJoin)
                stopSourceTracksForSeek(hasVideo, hasAudio);

            restartSourceTracksForSeek(hasVideo, hasAudio);

            /* Apply video seek after track re-select; unselectTrack/selectTrack resets
               the extractor read position, so seekTo must happen after selectTrack. */
            if (hasVideo)
                extractor_->seekTo(videoTrackIndex_, seekTargetUs_, seekMode);

            if (hasVideo)
                restartVideoDecoderForSeek();

            if (hasVideo)
                sendVideoCsdIfNeeded(&videoMeta);

            if (hasVideo && !videoDecoder_->startReader(&videoCtx)) {
                videoReader.started = false;
                videoReader.exited = true;
                pthread_mutex_lock(&mutex_);
                seekVideoDone_ = true;
                seekBaseUs_ = seekTargetUs_;
                seekVideoFirstPtsUs_ = seekTargetUs_;
                pthread_cond_broadcast(&cond_);
                pthread_mutex_unlock(&mutex_);
            } else if (hasVideo) {
                videoReader.started = true;
                videoReader.exited = false;
            }

            waitVideoSeekFirstAu(hasVideo, &videoReader, seekTargetUs_);

            pthread_mutex_lock(&mutex_);
            if (!exitThreads_ && hasAudio)
                seekTimeUs = hasVideo ? seekVideoFirstPtsUs_ : seekTargetUs_;
            pthread_mutex_unlock(&mutex_);

            /* A chunk-error seek that produced no video AU leaves seekTimeUs at the -2
               sentinel, so there is no valid position to reposition audio to. NuPlayer
               skips the audio seek in the same situation (GenericSource::doSeek only
               seeks audio when the video read resolved -2 to a real pts). Nothing can be
               recovered from here, so end playback instead of seeking audio to garbage. */
            bool chunkErrorSeekLost = chunkErrorSeek && hasVideo && seekTimeUs == (__s64)-2;
            if (chunkErrorSeekLost) {
                PRINT_ERROR("chunk error seek produced no video au, end playback");
                pthread_mutex_lock(&mutex_);
                seekAudioDone_ = true;
                seekAudioPending_ = false;
                pthread_cond_broadcast(&cond_);
                pthread_mutex_unlock(&mutex_);
                videoReader.eos = true;
                audioReader.eos = true;
            }

            /* Store audio seek in extractor before starting the audio reader */
            if (hasAudio && !chunkErrorSeekLost) {
                AtcExtSeekMode audioSeekMode = (seekTargetUs_ == (__s64)-2) ? ATC_EXT_SEEK_NEXT_SYNC
                    : (hasVideo ? ATC_EXT_SEEK_PREVIOUS_SYNC : ATC_EXT_SEEK_NEXT_SYNC);
                extractor_->seekTo(audioTrackIndex_, seekTimeUs, audioSeekMode);
            }

            if (!exitThreads_ && audioDecoderReady && !chunkErrorSeekLost)
                seekAudioDecoderAfterVideo(seekTimeUs, seekResumeAfter, seekAlreadyPaused,
                    &audioPausedByPlayer);

            pthread_mutex_lock(&mutex_);
            if (hasAudio && !chunkErrorSeekLost)
                seekAudioPending_ = true;
            pthread_mutex_unlock(&mutex_);

            if (chunkErrorSeekLost) {
                audioReader.started = false;
                audioReader.exited = true;
            } else if (hasAudio && !audioDecoder_->startReader(&audioCtx)) {
                audioReader.started = false;
                audioReader.exited = true;
                pthread_mutex_lock(&mutex_);
                seekAudioDone_ = true;
                seekAudioPending_ = false;
                pthread_cond_broadcast(&cond_);
                pthread_mutex_unlock(&mutex_);
            } else if (hasAudio) {
                audioReader.started = true;
                audioReader.exited = false;
            }

            waitAudioSeekFirstAu(hasAudio);

            finishSeekState(hasVideo, hasAudio, audioDecoderReady,
                &audioPausedByPlayer, &seekResumeAfter);
            PRINT_INFO("Parser repositioned to %lld, base pts:%lld ms", seekPositionMs_, seekBaseUs_ / 1000);

            /*
             * Report the finished reposition, the caller stops reporting the
             * playback position while a seek is in flight and needs this to
             * start again.  Only for a seek the caller asked for: a chunk error
             * retry repositions on its own and the caller knows nothing about
             * it, so telling it a seek completed would be wrong.
             */
            if (!chunkErrorSeek) {
                notifyInfo(SeekComplete, 0);
            }

            /* Track whether consecutive chunk-error retries actually advance. The demuxer
               can keep resolving -2 to the same position, in which case retrying forever
               would livelock playback; requestChunkErrorRetry() refuses once the stall
               count is reached. Any retry that lands somewhere new clears the count. */
            if (chunkErrorSeek) {
                pthread_mutex_lock(&mutex_);
                __s64 landedUs = hasVideo ? seekVideoFirstPtsUs_ : seekBaseUs_;
                if (landedUs != chunkErrorLastPtsUs_) {
                    chunkErrorLastPtsUs_ = landedUs;
                    chunkErrorRetryCount_ = 0;
                } else {
                    PRINT_INFO("chunk error retry landed at same pts:%lld ms, stall count:%d",
                        landedUs / 1000, chunkErrorRetryCount_);
                }
                pthread_mutex_unlock(&mutex_);
            }
        } else if (doAudioPause) {
            if (audioDecoder_ != NULL && audioDecoder_->pause())
                audioPausedByPlayer = true;
        } else if (doAudioResume) {
            if (audioDecoder_ != NULL && audioDecoder_->resume())
                audioPausedByPlayer = false;
        }
        usleep(10000);
    } while ((hasVideo && !videoReader.eos) || (hasAudio && !audioReader.eos));

THREAD_EXIT:
    PRINT_INFO("stoppedByRequest:%d, audioDecoderReady:%d, audioCtx.eosQueued:%d, videoCtx.eosQueued:%d\n", 
		stoppedByRequest, audioDecoderReady, audioCtx.eosQueued, videoCtx.eosQueued);

    stopAndJoinReaders(hasVideo, hasAudio, &videoReader, &audioReader, &videoInputQueueDisabledOnExit,
        stoppedByRequest, &completedNaturally);

    /* startReader() copies the ctx into the decoder, so reader-thread updates to
       eosQueued/lastPts live in the decoder's internal copy. Sync them back here
       so the fallback EOS-drain logic below observes the correct state. */
    if (hasVideo && videoDecoder_ != NULL) {
        const VideoReaderCtx &v = videoDecoder_->readerCtx();
        videoCtx.eosQueued = v.eosQueued;
        videoCtx.lastPts = v.lastPts;
    }
    if (hasAudio && audioDecoder_ != NULL) {
        const AudioReaderCtx &a = audioDecoder_->readerCtx();
        audioCtx.eosQueued = a.eosQueued;
        audioCtx.lastPts = a.lastPts;
    }

    /* Video EOS drain is normally handled inside videoReaderLoop. This is a fallback for
       the case where the reader exited without queueing EOS (e.g. read error / not started),
       so trailing frames inside decoder can still be drained. */
    if (!stoppedByRequest && hasVideo && !videoCtx.eosQueued) {
        videoDecoder_->setStopRequested(false);
        if (videoDecoder_->queueInputBuffer(NULL, 0, videoCtx.lastPts)) {
            videoCtx.eosQueued = true;
            if (completedNaturally && videoDecoder_->waitEosDone(-1) != 0)
                PRINT_ERROR("wait video eos done error");
        } else {
                PRINT_ERROR("queue eos fail");
        }
    }
    if (!stoppedByRequest && audioDecoderReady && !audioCtx.eosQueued) {
        pthread_mutex_lock(&audioDecoderCtx.lock);
        audioDecoderCtx.eos_done = 0;
        pthread_mutex_unlock(&audioDecoderCtx.lock);
        if (audio_decoder_queue(audioDecoder_, NULL, 0, audioCtx.lastPts) && completedNaturally) {
            if (audio_wait_eos_done(audioDecoder_, 1000) != 0)
                PRINT_ERROR("wait audio eos done error");
        }
    }

    if (renderer_ != NULL)
        renderer_->pauseClock();

    pthread_mutex_lock(&mutex_);
    if (completedNaturally) {
        state_ = Stopped;
        if (videoDecoder_ && hasVideo) {
            videoDecoder_->stop();
            videoDecoderReady_ = false;
        }
        notifyStateChanged(StoppedState);
    }
    pthread_mutex_unlock(&mutex_);

    if (hasAudio)
        stopSourceTrack(true);
    if (hasVideo)
        stopSourceTrack(false);
RUN_ERROR:
{
    bool stoppedByApp = exitThreads_;
    pthread_mutex_lock(&mutex_);
    if (stoppedByApp) {
        state_ = Stopped;
    } else {
        state_ = Error;
    }
    pthread_mutex_unlock(&mutex_);

    cleanupDecoderAndSource(&audioDecoderReady);

    pthread_mutex_lock(&mutex_);
    if (!stoppedByApp)
        notifyStateChanged(ErrorState);
    pthread_mutex_unlock(&mutex_);
    PRINT_ERROR("parser thread exit on %s", stoppedByApp ? "stop request" : "error, notified app");
}
}

void MediaPlayer::startClockIfNeeded(__s64 pts)
{
    currentPositionMs_ = pts / 1000;
    pthread_mutex_lock(&mutex_);
    if (seekClockStartPending_ && state_ == Playing) {
        seekClockStartPending_ = false;
        if (renderer_ != NULL)
            renderer_->startClock();
        pthread_cond_broadcast(&cond_);
    }
    pthread_mutex_unlock(&mutex_);

}
// Set state change callback
void MediaPlayer::setStateCallback(MediaPlayerStateCallback callback, void* userData)
{
    pthread_mutex_lock(&mutex_);
    m_stateCallback = callback;
    m_callbackUserData = userData;
    pthread_mutex_unlock(&mutex_);
    PRINT_INFO("MediaPlayer state callback set: %p (userData: %p)", callback, userData);
}

void MediaPlayer::setInfoCallback(MediaPlayerInfoCallback callback, void* userData)
{
    pthread_mutex_lock(&mutex_);
    m_infoCallback = callback;
    m_infoCallbackUserData = userData;
    pthread_mutex_unlock(&mutex_);
    PRINT_INFO("MediaPlayer info callback set: %p (userData: %p)", callback, userData);
}

void MediaPlayer::setErrorCallback(MediaPlayerErrorCallback callback, void* userData)
{
    pthread_mutex_lock(&mutex_);
    m_errorCallback = callback;
    m_errorCallbackUserData = userData;
    pthread_mutex_unlock(&mutex_);
    PRINT_INFO("MediaPlayer error callback set: %p (userData: %p)", callback, userData);
}

// Notify state change to registered callback
void MediaPlayer::notifyStateChanged(media_play_state newState)
{
    if (m_playState == newState)
        return;
    PRINT_INFO("MediaPlayer state changed: %d -> %d, posting notify", m_playState, newState);
    m_playState = newState;
    if (notifyHandler_ == NULL)
        return;
    AMessage *msg = AMessage::create(kWhatStateChanged, notifyHandler_);
    msg->setInt32("state", static_cast<int>(newState));
    msg->post();
    msg->release();
}

void MediaPlayer::notifyInfo(media_info_type infoType, int extra)
{
    PRINT_INFO("MediaPlayer info notify: type:%d extra:%d", infoType, extra);
    if (notifyHandler_ == NULL)
        return;
    AMessage *msg = AMessage::create(kWhatInfo, notifyHandler_);
    msg->setInt32("type", static_cast<int>(infoType));
    msg->setInt32("extra", extra);
    msg->post();
    msg->release();
}

void MediaPlayer::notifyError(media_error_type errorType, int extra)
{
    PRINT_INFO("MediaPlayer error notify: type:%d extra:%d", errorType, extra);
    if (notifyHandler_ == NULL)
        return;
    AMessage *msg = AMessage::create(kWhatError, notifyHandler_);
    msg->setInt32("type", static_cast<int>(errorType));
    msg->setInt32("extra", extra);
    msg->post();
    msg->release();
}

void MediaPlayer::NotifyHandler::onMessageReceived(AMessage *msg)
{
    switch (msg->what()) {
    case kWhatStateChanged: {
        int32_t state;
        if (!msg->findInt32("state", &state))
            break;
        MediaPlayerStateCallback cb;
        void *userData;
        pthread_mutex_lock(&mPlayer->mutex_);
        cb = mPlayer->m_stateCallback;
        userData = mPlayer->m_callbackUserData;
        pthread_mutex_unlock(&mPlayer->mutex_);
        if (cb)
            cb(state, userData);
        break;
    }
    case kWhatInfo: {
        int32_t type, extra;
        if (!msg->findInt32("type", &type) || !msg->findInt32("extra", &extra))
            break;
        MediaPlayerInfoCallback cb;
        void *userData;
        pthread_mutex_lock(&mPlayer->mutex_);
        cb = mPlayer->m_infoCallback;
        userData = mPlayer->m_infoCallbackUserData;
        pthread_mutex_unlock(&mPlayer->mutex_);
        if (cb)
            cb(type, extra, userData);
        if(type == static_cast<int>(VideoDataError)) {
            mPlayer->videoStreamEverErrored_ = true;
        }else if(type == static_cast<int>(AudioDataError)) {
            mPlayer->audioStreamEverErrored_ = true;
        }
        break;
    }
    case kWhatError: {
        int32_t type = 0, extra = 0;
        MediaPlayerErrorCallback errCb;
        MediaPlayerInfoCallback infoCb;
        void *errUserData, *infoUserData;
        bool useInfo = false;
        int32_t infoType = 0;
        pthread_mutex_lock(&mPlayer->mutex_);
        errCb = mPlayer->m_errorCallback;
        errUserData = mPlayer->m_errorCallbackUserData;
        infoCb = mPlayer->m_infoCallback;
        infoUserData = mPlayer->m_infoCallbackUserData;
        if (msg->findInt32("type", &type) && msg->findInt32("extra", &extra)) {
            /* notifyError path: type/extra carried directly */
        } else {
            /* postDecoderError path: isAudio/op/code -> reconstruct */
            int32_t isAudio = 0, op = 0, code = 0;
            msg->findInt32("isAudio", &isAudio);
            msg->findInt32("op", &op);
            msg->findInt32("code", &code);
            extra = ((isAudio & 0xFF) << 24) | ((op & 0xFF) << 16) | (code & 0xFFFF);
            type = static_cast<int>(UnknownError);
            //if (op == DEC_ERR_OP_ERR_STREAM) {
                if (isAudio) {
                    mPlayer->audioStreamError_ = true;
                    /* Two streams and the other (video) has not errored yet:
                       report AudioDataError as info instead of UnknownError */
                    if (mPlayer->videoTrackIndex_ != (size_t)-1 &&
                        !mPlayer->videoStreamEverErrored_) {
                        useInfo = true;
                        infoType = static_cast<int>(AudioDataError);
                        PRINT_INFO("AudioDataError");
                    }
                    mPlayer->audioStreamEverErrored_ = true;
                } else {
                    mPlayer->videoStreamError_ = true;
                    /* Two streams and the other (audio) has not errored yet:
                       report VideoDataError as info instead of UnknownError */
                    if (mPlayer->audioTrackIndex_ != (size_t)-1 &&
                        !mPlayer->audioStreamEverErrored_) {
                        PRINT_INFO("VideoDataError");
                        useInfo = true;
                        infoType = static_cast<int>(VideoDataError);
                    }
                    mPlayer->videoStreamEverErrored_ = true;
                }
                pthread_cond_broadcast(&mPlayer->cond_);
            //}
        }
        pthread_mutex_unlock(&mPlayer->mutex_);
        if (useInfo) {
            if (infoCb)
                infoCb(infoType, extra, infoUserData);
        } else {
            if (errCb)
                errCb(type, extra, errUserData);
        }
        break;
    }
    default:
        break;
    }
}
