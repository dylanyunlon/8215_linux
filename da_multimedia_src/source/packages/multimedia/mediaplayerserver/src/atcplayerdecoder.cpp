#include <libgen.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "AMessage.h"
#include <OMX_Core.h>
#include "atcplayerdecoder.h"
#include "atcmediaplayer.h"
#include "atcaudiocodechelper.h"
#include "atcplayerrenderer.h"

#include "mm_log.h"
#ifdef LOG_TAG
#undef LOG_TAG
#endif
#define LOG_TAG "[MM][MP][DECODER]"

#define PRINT_DEBUG(format, arg...)  MMLOG_DEBUG(LOG_MOD_DT, format, ##arg)
#define PRINT_INFO(format, arg...)   MMLOG_INFO(LOG_MOD_DT, format, ##arg)
#define PRINT_ERROR(format, arg...)  MMLOG_ERROR(LOG_MOD_DT, format, ##arg)

static void postDecoderError(AHandler *handler, int isAudio, int operation, int errorCode)
{
    if (handler == NULL)
        return;
    AMessage *msg = AMessage::create(kWhatError, handler);
    msg->setInt32("isAudio", isAudio);
    msg->setInt32("op", operation);
    msg->setInt32("code", errorCode);
    msg->post();
    msg->release();
}

void AtcVideoDecoder::onVideoInputBufferAvailable(void *inst, AVCodecBuffer *codecBuffer)
{
    AtcVideoDecoder *decoder = (AtcVideoDecoder *)inst;
    if (decoder == NULL || codecBuffer == NULL) {
        return;
    }

    PRINT_DEBUG("enter, codecBuffer:%p, base:%p, capacity:%d\n",
        codecBuffer, codecBuffer->base(), codecBuffer->capacity());

    if (decoder->videoInputBufferQ_ != NULL) {
        async_queue_push(decoder->videoInputBufferQ_, codecBuffer);
    }
}

void AtcVideoDecoder::onVideoOutputBufferAvailable(void *inst, AVCodecBuffer *codecBuffer)
{
    AtcVideoDecoder *decoder = (AtcVideoDecoder *)inst;
    if (decoder == NULL || codecBuffer == NULL) {
        return;
    }
    AMessage* req = AMessage::create(kWhatOutputBufferAvailable, decoder);
    req->setPointer("codecbuf", codecBuffer);
    req->post();
    req->release();
}

void AtcVideoDecoder::onVideoError(void *inst, int errorCode)
{
    AtcVideoDecoder *decoder = (AtcVideoDecoder *)inst;
    if (decoder == NULL) {
        return;
    }
    PRINT_ERROR("video decoder stream error:%d", errorCode);
    postDecoderError(decoder->notifyHandler_, 0, DEC_ERR_OP_ERR_STREAM, errorCode);
}

AtcVideoDecoder::AtcVideoDecoder()
    : AHandler(ALooper::create("ATCVideoDec")), codec_(NULL), callback_(NULL), started_(false),
      mReaderStarted(false), notifyHandler_(NULL)
{
    memset(&mReaderThread, 0, sizeof(mReaderThread));
    mLooper = looper();
    if (mLooper) {
        mLooper->start();
    }

    videoInputBufferQ_ = async_queue_new();
    if (videoInputBufferQ_ == NULL) {
        PRINT_ERROR("prepareVideoDecoder failed, input queue is null\r\n");
    }

    pthread_mutex_init(&mStateLock, NULL);
    pthread_cond_init(&mStateCond, NULL);
    mEosDone = false;
    mStopRequested = false;
    mFlushing = false;
}

AtcVideoDecoder::~AtcVideoDecoder()
{
    PRINT_INFO("destruct AtcVideoDecoder\r\n");
    release();
    if (mLooper) {
        mLooper->stop(true);
        delete mLooper;
        mLooper = NULL;
    }
    PRINT_INFO("destruct mLooper\r\n");
    if(videoInputBufferQ_) {
        async_queue_free(videoInputBufferQ_);
        videoInputBufferQ_ = NULL;
    }
    pthread_mutex_destroy(&mStateLock);
    pthread_cond_destroy(&mStateCond);
    PRINT_INFO("destruct AtcVideoDecoder done\r\n");
}

void AtcVideoDecoder::onMessageReceived(AMessage *msg)
{
    // placeholder - will be implemented in future steps
    switch (msg->what()) {
        case kWhatInputBufferAvailable:
            break;

        case kWhatOutputBufferAvailable:
        {
            AVCodecBuffer *codecBuffer = NULL;
            msg->findPointer("codecbuf", (void**)&codecBuffer);
            if (codecBuffer == NULL) {
                PRINT_ERROR("can not find codec buf\n");
                break;
            }
    
            MediaPlayer *player = mVideoCtx.player;
            uint32_t flags = codecBuffer->flags();
            PRINT_INFO("enter, codecBuffer:%p, base:%p, flags:0x%x\n", codecBuffer, codecBuffer->base(), flags);

            /* While flushing (between flush() and start()), do not render or waitUs.
               Return the buffer to the codec immediately so codec_->start() after a
               seek flush can reclaim all output buffers without blocking. */
            pthread_mutex_lock(&mStateLock);
            bool flushing = mFlushing;
            pthread_mutex_unlock(&mStateLock);

            if (flushing) {
                PRINT_INFO("flushing, skip render, return buffer:%p\n", codecBuffer);
                //releaseOutputBuffer(codecBuffer, false);
            } else if (player != NULL) {
                player->startClockIfNeeded(codecBuffer->pts() / 1000);
                if (player->renderer_) {
                    player->renderer_->renderVideoFrame(player->videoDecoder_, codecBuffer);
                }
            }

            if (flags & BUFFER_FLAG_EOS) {
                pthread_mutex_lock(&mStateLock);
                mEosDone = true;
                pthread_cond_broadcast(&mStateCond);
                pthread_mutex_unlock(&mStateLock);
                PRINT_INFO("video decoder output EOS done\n");
            }
        }
        break;

        default:
            break;
    }
}

bool AtcVideoDecoder::configure(const std::string& mime, __u32 width, __u32 height, __u32 framerate, __u32 composeau,
    IAtcSurface *surface, TimeSource *clock)
{
    int ret = 0;

    release();

    if (surface == NULL) {
        PRINT_ERROR("configure failed, video surface is null");
        return false;
    }

    codec_ = AVCodec::CreateByType(mime);
    if (codec_ == NULL) {
        PRINT_ERROR("configure failed, mime:%s", mime.c_str());
        postDecoderError(notifyHandler_, 0, DEC_ERR_OP_CREATE, 0);
        return false;
    }

    AMessage *format = AMessage::create(0, NULL);
    if (format == NULL) {
        PRINT_ERROR("create format message failed");
        release();
        return false;
    }
    format->setInt32("width", (int32_t)width);
    format->setInt32("height", (int32_t)height);
    format->setInt32("frame-rate", (int32_t)framerate);
    format->setInt32("compose-au", (int32_t)composeau);
    format->setPointer("surface", (void*)surface);
    ret = codec_->configure(format);
    format->release();
    if (ret) {
        PRINT_ERROR("video codec configure failed:%d", ret);
        postDecoderError(notifyHandler_, 0, DEC_ERR_OP_CONFIGURE, ret);
        release();
        return false;
    }

    callback_ = new BufferCallback(this, onVideoInputBufferAvailable, onVideoOutputBufferAvailable, onVideoError);
    if (callback_ == NULL) {
        PRINT_ERROR("create video callback failed");
        release();
        return false;
    }

    ret = codec_->setCallback(callback_);
    if (ret) {
        PRINT_ERROR("video codec setCallback failed:%d", ret);
        release();
        return false;
    }

    return true;
}

bool AtcVideoDecoder::start()
{
    int ret = 0;

    if (codec_ == NULL)
        return false;
	
    PRINT_INFO("AtcVideoDecoder start\r\n");
    if (videoInputBufferQ_ != NULL)
        async_queue_enable(videoInputBufferQ_);

    ret = codec_->start();
    if (ret) {
        PRINT_ERROR("video codec start failed:%d", ret);
        postDecoderError(notifyHandler_, 0, DEC_ERR_OP_START, ret);
        return false;
    }

    /* Codec has reclaimed all buffers; looper may render again. */
    pthread_mutex_lock(&mStateLock);
    mFlushing = false;
    pthread_mutex_unlock(&mStateLock);

    started_ = true;
    PRINT_INFO("AtcVideoDecoder start done\r\n");
    return true;
}

void AtcVideoDecoder::stop()
{
    PRINT_INFO("AtcVideoDecoder stop\r\n");
    if (codec_ != NULL) {
        codec_->stop();
        started_ = false;
    }
    PRINT_INFO("AtcVideoDecoder stop done\r\n");
}

void AtcVideoDecoder::release()
{
    PRINT_INFO("AtcVideoDecoder release\r\n");
    if (codec_ != NULL) {
        if (started_)
            codec_->stop();
        codec_->release();
        delete codec_;
        codec_ = NULL;
    }

    if (callback_ != NULL) {
        delete callback_;
        callback_ = NULL;
    }

    started_ = false;
    PRINT_INFO("AtcVideoDecoder release done\r\n");
}

bool AtcVideoDecoder::flush()
{
    if (codec_ == NULL)
        return false;
    PRINT_INFO("AtcVideoDecoder flush\r\n");

    /* Mark flushing and wake any looper thread blocked in waitUs() so it returns
       the held output buffer before we touch the codec. Kept set until start()
       completes so subsequent kWhatOutputBufferAvailable messages also skip
       renderVideoFrame and do not re-block on waitUs while codec_->start() is
       reclaiming buffers. */
    pthread_mutex_lock(&mStateLock);
    mFlushing = true;
    pthread_cond_broadcast(&mStateCond);
    pthread_mutex_unlock(&mStateLock);

    int ret = codec_->flush();
    if (ret != 0) {
        PRINT_ERROR("video codec flush failed:%d", ret);
        postDecoderError(notifyHandler_, 0, DEC_ERR_OP_FLUSH, ret);
        return false;
    }

    if (videoInputBufferQ_ != NULL) {
        async_queue_clear(videoInputBufferQ_);
    }
    pthread_mutex_lock(&mStateLock);
    mEosDone = false;
    mStopRequested = false;
    pthread_mutex_unlock(&mStateLock);
    PRINT_INFO("AtcVideoDecoder done\r\n");
    return true;
}

bool AtcVideoDecoder::pause()
{
    if (codec_ == NULL)
        return false;
    return codec_->pause() == 0;
}

bool AtcVideoDecoder::resume()
{
    if (codec_ == NULL)
        return false;
    return codec_->resume() == 0;
}

AVCodec *AtcVideoDecoder::codec() const
{
    return codec_;
}

bool AtcVideoDecoder::queueInputBuffer(__u8 *data, __u32 len, int64_t pts, bool isCsd)
{
    if (codec_ == NULL)
        return false;

    AVCodecBuffer *codecBuffer = (AVCodecBuffer *)async_queue_pop(videoInputBufferQ_);
    if (codecBuffer == NULL) {
        PRINT_ERROR("get input buf failed, input buffer is null\r\n");
        return false;
    }

    if (len > 0) {
        if (data == NULL || codecBuffer->base() == NULL) {
            PRINT_ERROR("invalid buffer, data:%p, base:%p\r\n", data, codecBuffer->base());
            codecBuffer->setRange(0, 0);
            codecBuffer->setBufferInfo(0, 0, pts, BUFFER_FLAG_EOS);
            codec_->queueInputBuffer(codecBuffer);
            return false;
        }
        if (len > codecBuffer->capacity()) {
            PRINT_ERROR("input too large, len:%d, capacity:%d\r\n", len, codecBuffer->capacity());
            codecBuffer->setRange(0, 0);
            codecBuffer->setBufferInfo(0, 0, pts, BUFFER_FLAG_EOS);
            codec_->queueInputBuffer(codecBuffer);
            return false;
        }
        memcpy(codecBuffer->base(), data, len);
    }

    codecBuffer->setRange(0, len);

    uint32_t flags = 0;
    if (isCsd) {
        flags = BUFFER_FLAG_CODECCONFIG;
    }
    if (len == 0) {
        flags = BUFFER_FLAG_EOS;
    }
    codecBuffer->setBufferInfo(0, 0, pts, flags);

    int ret = codec_->queueInputBuffer(codecBuffer);
    if (ret != 0) {
        PRINT_ERROR("video queueInputBuffer failed:%d", ret);
        return false;
    }
    PRINT_DEBUG("queueInputBuffer done\n");
    return true;
}

bool AtcVideoDecoder::releaseOutputBuffer(AVCodecBuffer *buffer, bool render)
{
    if (codec_ == NULL || buffer == NULL)
        return false;
    pthread_mutex_lock(&mStateLock);
    if (mFlushing) {
        PRINT_INFO("discard buffer(%p) after flush.\r\n", buffer);
        pthread_mutex_unlock(&mStateLock);
        return false;
    }
    pthread_mutex_unlock(&mStateLock);

    return codec_->releaseOutputBuffer(buffer, render) == 0;
}

int AtcVideoDecoder::waitEosDone(int timeoutMs)
{
    pthread_mutex_lock(&mStateLock);
    int ret = 0;
    if (timeoutMs == -1) {
        /* 无超时，死等直到 EOS 输出或 stop 唤醒 */
        while (!mEosDone && !mStopRequested) {
            pthread_cond_wait(&mStateCond, &mStateLock);
        }
    } else {
        if (timeoutMs <= 0) {
            pthread_mutex_unlock(&mStateLock);
            return -1;
        }
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += timeoutMs / 1000;
        ts.tv_nsec += (timeoutMs % 1000) * 1000000;
        if (ts.tv_nsec >= 1000000000) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000;
        }
        while (!mEosDone && !mStopRequested && ret == 0) {
            ret = pthread_cond_timedwait(&mStateCond, &mStateLock, &ts);
        }
    }
    int done = mEosDone;
    int stopped = mStopRequested;
    pthread_mutex_unlock(&mStateLock);

    PRINT_INFO("video waitEosDone exit, done:%d, stopped:%d, ret:%d", done, stopped, ret);
    return (done && !stopped) ? 0 : -1;
}

void AtcVideoDecoder::setStopRequested(bool requested)
{
    pthread_mutex_lock(&mStateLock);
    mStopRequested = requested;
    if (requested)
        pthread_cond_broadcast(&mStateCond);
    pthread_mutex_unlock(&mStateLock);
}

bool AtcVideoDecoder::waitUs(__s64 timeoutUs)
{
    if (timeoutUs <= 0)
        return false;

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeoutUs / 1000000;
    ts.tv_nsec += (timeoutUs % 1000000) * 1000;
    if (ts.tv_nsec >= 1000000000) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000;
    }

    pthread_mutex_lock(&mStateLock);
    int ret = 0;

    while (!mStopRequested && !mFlushing && ret == 0) {
        ret = pthread_cond_timedwait(&mStateCond, &mStateLock, &ts);
    }
    bool interrupted = mStopRequested;
    pthread_mutex_unlock(&mStateLock);

    PRINT_INFO("waitUs exit, timeoutUs:%lldms, interrupted:%d, ret:%d",
               timeoutUs / 1000, interrupted, ret);
    return interrupted;
}

AtcAudioDecoder::AtcAudioDecoder()
    : AHandler(ALooper::create("ATCAudioDec")), ctx_(NULL), callback_(NULL), mReaderStarted(false),
      notifyHandler_(NULL)
{
    memset(&mReaderThread, 0, sizeof(mReaderThread));
    mLooper = looper();
    if (mLooper) {
        mLooper->start();
    }
}

AtcAudioDecoder::~AtcAudioDecoder()
{
    PRINT_INFO("destruct AtcAudioDecoder\r\n");
    release();
    if (mLooper) {
        mLooper->stop(true);
        delete mLooper;
        mLooper = NULL;
    }
    PRINT_INFO("destruct AtcAudioDecoder done\r\n");
}

void AtcAudioDecoder::onMessageReceived(AMessage *msg)
{
    // placeholder - will be implemented in future steps
}

void AtcAudioDecoder::onAudioError(void *inst, int errorCode)
{
    AtcAudioDecoder *decoder = (AtcAudioDecoder *)inst;
    if (decoder == NULL) {
        return;
    }
    PRINT_ERROR("audio decoder stream error:%d", errorCode);
    if (decoder->ctx_ != NULL) {
        pthread_mutex_lock(&decoder->ctx_->lock);
        decoder->ctx_->error_seen = 1;
        pthread_mutex_unlock(&decoder->ctx_->lock);
    }
    postDecoderError(decoder->notifyHandler_, 1, DEC_ERR_OP_ERR_STREAM, errorCode);
}

bool AtcAudioDecoder::configure(AudioDecoderCtx *ctx, const char *mime, bool hasVideo, void *decInfo, __u32 decInfoLen)
{
    AVCodec *decoder = NULL;
    AMessage *format = NULL;

    (void)decInfoLen;

    release();

    if (ctx == NULL || mime == NULL)
        return false;

    ctx_ = ctx;
    ctx_->decoder = NULL;
    ctx_->eosBuffer = NULL;
    ctx_->error_seen = 0;
    ctx_->eos_done = 0;
    ctx_->has_video = hasVideo ? 1 : 0;
    ctx_->started = 0;
    ctx_->stop_requested = false;

    decoder = AVCodec::CreateByType(mime);
    if (decoder == NULL) {
        postDecoderError(notifyHandler_, 1, DEC_ERR_OP_CREATE, 0);
        return false;
    }

    format = AMessage::create(0, NULL);
    if (format == NULL) {
        decoder->release();
        delete decoder;
        return false;
    }

    /* priAudioParam is fully built by the extractor; pass csdData directly. */
    format->setPointer("decInfo", decInfo);

    int ret = decoder->configure(format);
    if (ret != 0) {
        PRINT_ERROR("audio codec configure failed:%d", ret);
        postDecoderError(notifyHandler_, 1, DEC_ERR_OP_CONFIGURE, ret);
        decoder->release();
        delete decoder;
        format->release();
        return false;
    }

    callback_ = new BufferCallback(this, NULL, NULL, onAudioError);
    if (callback_ == NULL) {
        PRINT_ERROR("create audio callback failed");
        decoder->release();
        delete decoder;
        format->release();
        return false;
    }

    ret = decoder->setCallback(callback_);
    if (ret != 0) {
        PRINT_ERROR("audio codec setCallback failed:%d", ret);
        delete callback_;
        callback_ = NULL;
        decoder->release();
        delete decoder;
        format->release();
        return false;
    }

    ret = decoder->start();
    if (ret != 0) {
        PRINT_ERROR("audio codec start failed:%d", ret);
        postDecoderError(notifyHandler_, 1, DEC_ERR_OP_START, ret);
        delete callback_;
        callback_ = NULL;
        decoder->release();
        delete decoder;
        format->release();
        return false;
    }

    ctx_->decoder = decoder;
    ctx_->started = 1;

    format->release();
    return true;
}

bool AtcAudioDecoder::start()
{
    if (ctx_ == NULL || ctx_->decoder == NULL)
        return false;
	
    PRINT_INFO("AtcAudioDecoder start\r\n");
    int ret = ctx_->decoder->start();
    if (ret != 0) {
        PRINT_ERROR("audio codec start failed:%d", ret);
        postDecoderError(notifyHandler_, 1, DEC_ERR_OP_START, ret);
        return false;
    }
    ctx_->started = 1;
    PRINT_INFO("AtcAudioDecoder start done\r\n");
    return true;
}

void AtcAudioDecoder::stop()
{
    PRINT_INFO("AtcAudioDecoder stop\r\n");
    if (ctx_ != NULL && ctx_->decoder != NULL) {
        ctx_->decoder->stop();
        ctx_->started = 0;
    }
    PRINT_INFO("AtcAudioDecoder stop done\r\n");
}

void AtcAudioDecoder::release()
{
    PRINT_INFO("AtcAudioDecoder release\r\n");
    if (ctx_ != NULL && ctx_->decoder != NULL) {
        ctx_->decoder->stop();
        ctx_->decoder->release();
        delete ctx_->decoder;
        ctx_->decoder = NULL;
        ctx_->started = 0;
    }
    if (callback_ != NULL) {
        delete callback_;
        callback_ = NULL;
    }
    PRINT_INFO("AtcAudioDecoder release done\r\n");
}

bool AtcAudioDecoder::flush()
{
    if (ctx_ == NULL || ctx_->decoder == NULL)
        return false;
	
    PRINT_INFO("AtcAudioDecoder flush\r\n");
    int ret = ctx_->decoder->flush();
    if (ret != 0) {
        PRINT_ERROR("audio codec flush failed:%d", ret);
        postDecoderError(notifyHandler_, 1, DEC_ERR_OP_FLUSH, ret);
        return false;
    }
    PRINT_INFO("AtcAudioDecoder flush done\r\n");
    return true;
}

bool AtcAudioDecoder::pause()
{
    if (ctx_ == NULL || ctx_->decoder == NULL)
        return false;
    return ctx_->decoder->pause() == 0;
}

bool AtcAudioDecoder::resume()
{
    if (ctx_ == NULL || ctx_->decoder == NULL)
        return false;
    return ctx_->decoder->resume() == 0;
}

AVCodec *AtcAudioDecoder::codec() const
{
    return ctx_ != NULL ? ctx_->decoder : NULL;
}

bool AtcAudioDecoder::seekWithFlush(__s64 seekTimeUs, bool alreadyPaused, bool resumeAfterSeek)
{
    if (ctx_ == NULL || !ctx_->started)
        return false;

    if (!alreadyPaused && ctx_->decoder->pause())
        return false;

    int ret = ctx_->decoder->flush();
    if (ret) {
        PRINT_ERROR("audio seek flush failed:%d", ret);
        postDecoderError(notifyHandler_, 1, DEC_ERR_OP_FLUSH, ret);
        goto fail;
    }

    if (ctx_->eosBuffer != NULL) {
        PRINT_ERROR("return EOS Buffer: %p", ctx_->eosBuffer);
        ctx_->eosBuffer->setRange(0, 0);
        ctx_->eosBuffer->setBufferInfo(0, 0, 0, BUFFER_FLAG_EOS);
        ctx_->decoder->queueInputBuffer(ctx_->eosBuffer);
        ctx_->eosBuffer = NULL;
    }

    if (ctx_->decoder->setSeekTime(seekTimeUs))
        goto fail;

    ret = ctx_->decoder->start();
    if (ret) {
        PRINT_ERROR("audio seek start failed:%d", ret);
        postDecoderError(notifyHandler_, 1, DEC_ERR_OP_START, ret);
        goto fail;
    }

    if (resumeAfterSeek && ctx_->decoder->resume())
        return false;

    return true;

fail:
    if (resumeAfterSeek)
        ctx_->decoder->resume();
    return false;
}

bool AtcAudioDecoder::queueInput(__u8 *data, __u32 len, __s64 pts)
{
    int ret = 0;
    AVCodecBuffer *codecBuf = NULL;
    int count = 0;

    if (ctx_ == NULL || !ctx_->started)
        return false;

    while ((codecBuf == NULL) && !ctx_->error_seen && !ctx_->stop_requested && (count ++ < 3))
        codecBuf = ctx_->decoder->dequeueInputBuffer(1000);

    if (codecBuf == NULL) {
        PRINT_ERROR("can not get input buffer");
        return false;
    }

    if (len > codecBuf->capacity()) {
        PRINT_ERROR("audio input chunk too large: %u > %d", len, codecBuf->capacity());
        return false;
    }

    if (len > 0 && data) {
        if (ctx_->stop_requested) {
            codecBuf->setRange(0, 0);
            codecBuf->setBufferInfo(0, 0, 0, 0);
            ctx_->decoder->queueInputBuffer(codecBuf);
            return false;
        }
        memcpy(codecBuf->base(), data, len);
    }

    codecBuf->setRange(0, len);
    codecBuf->setBufferInfo(0, 0, pts, len == 0 ? BUFFER_FLAG_EOS : 0);

    ret = ctx_->decoder->queueInputBuffer(codecBuf);
    if (ret) {
        PRINT_ERROR("audio queueInputBuffer failed: 0x%x", (unsigned)ret);
        return false;
    }

    return true;
}

int AtcAudioDecoder::waitEosDone(int timeoutMs)
{
    AVCodecBuffer *codecBuf = NULL;
    int eosDone = 0;
    int errorSeen = 0;
    int stopRequested = 0;

    if (ctx_ == NULL || ctx_->decoder == NULL)
        return -1;
    PRINT_INFO("waitEosDone, timeoutMs:%d", timeoutMs);

    while (!ctx_->error_seen && !ctx_->stop_requested) {
        codecBuf = ctx_->decoder->dequeueInputBuffer(timeoutMs);
        if ((codecBuf != NULL) && (codecBuf->flags() & BUFFER_FLAG_EOS)) {
            ctx_->eos_done = 1;
            PRINT_INFO("saw EOS");
            break;
        }
    }
    PRINT_INFO("waitEosDone exit, codecBuf:%p", codecBuf);
    if (codecBuf != NULL) {
        ctx_->eosBuffer = codecBuf;
    }

    pthread_mutex_lock(&ctx_->lock);
    eosDone = ctx_->eos_done;
    errorSeen = ctx_->error_seen;
    stopRequested = ctx_->stop_requested;
    pthread_mutex_unlock(&ctx_->lock);

    if (errorSeen || stopRequested)
        return -1;
    return eosDone ? 0 : -1;
}

void AtcAudioDecoder::setStopRequested(bool requested)
{
    PRINT_INFO("AtcAudioDecoder setStopRequested:%d\r\n", requested);
    if (ctx_ != NULL && ctx_->decoder != NULL)
        ctx_->stop_requested = requested;
}

void AtcAudioDecoder::setHasVideo(bool hasVideo)
{
    if (ctx_ != NULL)
        ctx_->has_video = hasVideo ? 1 : 0;
}

AudioDecoderCtx *AtcAudioDecoder::context()
{
    return ctx_;
}

bool AtcAudioDecoder::started() const
{
    return ctx_ != NULL && ctx_->started;
}

// ============================================================
// AtcVideoDecoder reader thread
// ============================================================

void *AtcVideoDecoder::readerThreadEntry(void *arg)
{
    AtcVideoDecoder *self = (AtcVideoDecoder *)arg;
    self->videoReaderLoop(&self->mVideoCtx);
    return NULL;
}

bool AtcVideoDecoder::startReader(VideoReaderCtx *ctx)
{
    if (mReaderStarted || ctx == NULL || ctx->player == NULL)
        return false;

    mVideoCtx = *ctx;
    mReaderStarted = false;
    int err = pthread_create(&mReaderThread, 0, readerThreadEntry, this);
    if (err != 0) {
        PRINT_ERROR("fail in create video reader thread, err:%d", err);
        return false;
    }
    mReaderStarted = true;
    return true;
}

void AtcVideoDecoder::joinReader()
{
    if (videoInputBufferQ_ != NULL) {
        async_queue_disable(videoInputBufferQ_);
    }

    if (mReaderStarted) {
        PRINT_INFO(" %s -- videopthread_join\r\n", __FUNCTION__);
        pthread_join(mReaderThread, NULL);
        PRINT_INFO(" %s -- videopthread_join done\r\n", __FUNCTION__);
        mReaderStarted = false;
    }
}

void AtcVideoDecoder::videoReaderLoop(VideoReaderCtx *ctx)
{
    AtcExtBuffer sendBufInfo;
    __u32 readGeneration = 0;
    bool seekReadStarted = false;
    bool chunkRetryPending = false;

    if (ctx == NULL || ctx->player == NULL || ctx->extractor == NULL ||
        ctx->eos == NULL || ctx->stopRequested == NULL || ctx->exited == NULL)
        return;

    MediaPlayer *player = ctx->player;
    memset(&sendBufInfo, 0x00, sizeof(sendBufInfo));

    while (true) {
        bool doSeekRead = false;

        pthread_mutex_lock(&player->mutex_);
        while (!player->exitThreads_ && !*ctx->stopRequested) {
            if (player->seekInProgress_) {
                if (!player->seekVideoDone_ && (player->seekVideoPending_ || seekReadStarted)) {
                    doSeekRead = player->seekVideoPending_;
                    break;
                }
            } else if (player->state_ == MediaPlayer::Playing) {
                seekReadStarted = false;
                break;
            }
            pthread_cond_wait(&player->cond_, &player->mutex_);
        }
        if (player->exitThreads_ || *ctx->stopRequested) {
            PRINT_INFO("exit video loop:exitThreads_%d,stopRequested%d", player->exitThreads_, *ctx->stopRequested);
            pthread_mutex_unlock(&player->mutex_);
            break;
        }
        readGeneration = player->seekGeneration_;
        if (doSeekRead) {
            player->seekVideoPending_ = false;
            seekReadStarted = true;
        }
        pthread_mutex_unlock(&player->mutex_);

        /* Seek parameters were already stored via extractor->seekTo() in parserThreadFunc;
           extractor applies them automatically on the first readSampleData() after seekTo(). */
        AtcExtStatus mrResult = ctx->extractor->readSampleData(ctx->trackIndex, &sendBufInfo);
        pthread_mutex_lock(&player->mutex_);
        if (*ctx->stopRequested) {
            PRINT_INFO("exit video loop after readSampleData");
            pthread_mutex_unlock(&player->mutex_);
            break;
        }
        if (readGeneration != player->seekGeneration_) {
            seekReadStarted = false;
            pthread_mutex_unlock(&player->mutex_);
            PRINT_INFO("drop stale video buffer after seek generation changed");
            continue;
        }
        pthread_mutex_unlock(&player->mutex_);
        if (mrResult != ATC_EXT_OK && mrResult != ATC_EXT_EOS && mrResult != ATC_EXT_WOULD_BLOCK) {
            bool chunkError = (mrResult == ATC_EXT_ERROR_CHUNK);
            if (chunkError)
                PRINT_INFO("video chunk error, drain decoder before retry\n");
            else
                PRINT_ERROR("read video source buffer failed:%d", mrResult);
            pthread_mutex_lock(&player->mutex_);
            if (player->seekInProgress_ && !player->seekVideoDone_) {
                player->seekVideoDone_ = true;
                player->seekBaseUs_ = player->seekTargetUs_;
                player->seekVideoFirstPtsUs_ = player->seekTargetUs_;
                PRINT_INFO("***seekVideoDone***\n");
                pthread_cond_broadcast(&player->cond_);
            }
            pthread_mutex_unlock(&player->mutex_);
            /* An error chunk ends this track just like a real EOS: queue EOS to the decoder
               and wait for the buffered frames to be rendered before asking the player to
               seek(-2). NuPlayer does the same - GenericSource only calls signalEOS() on the
               packet queue and NuPlayer issues seekToAsync(-2) from Renderer::kWhatEOS, so
               everything read before the error is still played out. Requesting the seek here
               instead would flush the decoder and drop those frames. */
            if (chunkError && !*ctx->stopRequested) {
                pthread_mutex_lock(&mStateLock);
                mEosDone = false;
                pthread_mutex_unlock(&mStateLock);
                PRINT_INFO("queue eos to decoder after chunk error\n");
                ctx->eosQueued = queueInputBuffer(NULL, 0, ctx->lastPts);
                if (!ctx->eosQueued)
                    PRINT_ERROR("queue video EOS input failed after chunk error\n");
                else if (waitEosDone(-1) != 0)
                    PRINT_ERROR("wait video eos done error after chunk error\n");
                chunkRetryPending = player->requestChunkErrorRetry();
                if (chunkRetryPending)
                    PRINT_INFO("video chunk error, seek(-2) requested\n");
            }
            break;
        }

        if (sendBufInfo.size != 0) {
            if (player->seekInProgress_ && !player->seekVideoDone_ && seekReadStarted) {
                seekReadStarted = false;
                pthread_mutex_lock(&player->mutex_);
                player->seekVideoFirstPtsUs_ = sendBufInfo.ptsUs;
                player->seekBaseUs_ = sendBufInfo.ptsUs;
                player->seekVideoDone_ = true;
                pthread_cond_broadcast(&player->cond_);
                pthread_mutex_unlock(&player->mutex_);
                PRINT_INFO("video seek first pts is %lld\n", sendBufInfo.ptsUs);
            }
                PRINT_INFO("before queueInputBuffer\n");
            queueInputBuffer((__u8*)sendBufInfo.data, sendBufInfo.size, sendBufInfo.ptsUs);
            ctx->lastPts = sendBufInfo.ptsUs;
        }
        PRINT_INFO("status is %d, size is %d, ptsUs is %lld\n", sendBufInfo.status, sendBufInfo.size, sendBufInfo.ptsUs);
        if (sendBufInfo.status != ATC_EXT_OK && sendBufInfo.status != ATC_EXT_WOULD_BLOCK) {
            PRINT_INFO("may receive extractor eos:%d\n", sendBufInfo.status);
            pthread_mutex_lock(&player->mutex_);
            if (player->seekInProgress_ && !player->seekVideoDone_) {
                player->seekVideoDone_ = true;
                player->seekBaseUs_ = player->seekTargetUs_;
                player->seekVideoFirstPtsUs_ = player->seekTargetUs_;
                pthread_cond_broadcast(&player->cond_);
            }
            pthread_mutex_unlock(&player->mutex_);
            /* Queue EOS input to decoder and wait for it to drain all output frames,
               so that the trailing video frames buffered inside decoder can be rendered
               before reader exits. Mirrors audio reader's waitEosDone flow.
               Skip if stop has been requested to avoid blocking on a disabled input queue. */
            if (*ctx->stopRequested) {
                PRINT_INFO("skip video EOS drain, stop requested\n");
                break;
            }
            pthread_mutex_lock(&mStateLock);
            mEosDone = false;
            pthread_mutex_unlock(&mStateLock);
            PRINT_INFO("queue eos to decoder\n");
            ctx->eosQueued = queueInputBuffer(NULL, 0, sendBufInfo.ptsUs);
            PRINT_INFO("ctx->eosQueued:%d\n", ctx->eosQueued);
            if (!ctx->eosQueued) {
                PRINT_ERROR("queue video EOS input failed\n");
            } else if (waitEosDone(-1) != 0) {
                PRINT_ERROR("wait video eos done error\n");
            }
            break;
        }
    }

    pthread_mutex_lock(ctx->stateLock);
    if (!*ctx->stopRequested && !chunkRetryPending) {
        *ctx->eos = true;
        PRINT_INFO("video eos\n");
    }
    *ctx->exited = true;
    pthread_mutex_unlock(ctx->stateLock);
    pthread_cond_broadcast(&player->cond_);
    ctx->lastPts = sendBufInfo.ptsUs;
}

// ============================================================
// AtcAudioDecoder reader thread
// ============================================================

void *AtcAudioDecoder::readerThreadEntry(void *arg)
{
    AtcAudioDecoder *self = (AtcAudioDecoder *)arg;
    self->audioReaderLoop(&self->mAudioCtx);
    return NULL;
}

bool AtcAudioDecoder::startReader(AudioReaderCtx *ctx)
{
    if (mReaderStarted || ctx == NULL || ctx->player == NULL)
        return false;

    mAudioCtx = *ctx;
    mReaderStarted = false;
    int err = pthread_create(&mReaderThread, 0, readerThreadEntry, this);
    if (err != 0) {
        PRINT_ERROR("fail in create audio reader thread, err:%d", err);
        return false;
    }
    mReaderStarted = true;
    return true;
}

void AtcAudioDecoder::joinReader()
{
    if (mReaderStarted) {
        PRINT_INFO(" %s -- audiopthread_join\r\n", __FUNCTION__);
        pthread_join(mReaderThread, NULL);
        PRINT_INFO(" %s -- audiopthread_join done\r\n", __FUNCTION__);
        mReaderStarted = false;
    }
}

void AtcAudioDecoder::audioReaderLoop(AudioReaderCtx *ctx)
{
    AtcExtBuffer sendBufInfo;
    __u32 readGeneration = 0;
    bool seekReadStarted = false;
    bool chunkRetryPending = false;

    if (ctx == NULL || ctx->player == NULL || ctx->extractor == NULL ||
        ctx->eos == NULL || ctx->stopRequested == NULL || ctx->exited == NULL)
        return;

    MediaPlayer *player = ctx->player;
    memset(&sendBufInfo, 0x00, sizeof(sendBufInfo));

    while (true) {
        bool doSeekRead = false;

        pthread_mutex_lock(&player->mutex_);
        while (!player->exitThreads_ && !*ctx->stopRequested) {
            if (player->seekInProgress_) {
                if (!player->seekAudioDone_ && (player->seekAudioPending_ || seekReadStarted)) {
                    doSeekRead = player->seekAudioPending_;
                    break;
                }
            } else if (player->state_ == MediaPlayer::Playing) {
                seekReadStarted = false;
                break;
            }
            pthread_cond_wait(&player->cond_, &player->mutex_);
        }
        if (player->exitThreads_ || *ctx->stopRequested) {
            PRINT_INFO("exit audio loop:exitThreads_%d,stopRequested%d", player->exitThreads_, *ctx->stopRequested);
            pthread_mutex_unlock(&player->mutex_);
            break;
        }
        readGeneration = player->seekGeneration_;
        if (doSeekRead) {
            player->seekAudioPending_ = false;
            seekReadStarted = true;
            PRINT_INFO("audio seek read start, generation:%u", readGeneration);
        }
        pthread_mutex_unlock(&player->mutex_);

        AtcExtStatus mrResult = ctx->extractor->readSampleData(ctx->trackIndex, &sendBufInfo);
        pthread_mutex_lock(&player->mutex_);
        if (*ctx->stopRequested) {
            PRINT_INFO("exit audio loop after readSampleData");
            pthread_mutex_unlock(&player->mutex_);
            break;
        }
        if (readGeneration != player->seekGeneration_) {
            seekReadStarted = false;
            pthread_mutex_unlock(&player->mutex_);
            PRINT_INFO("drop stale audio buffer after seek generation changed");
            continue;
        }
        pthread_mutex_unlock(&player->mutex_);
        PRINT_DEBUG("mrResult is %d\n", mrResult);
        if (mrResult != ATC_EXT_OK && mrResult != ATC_EXT_EOS && mrResult != ATC_EXT_WOULD_BLOCK) {
            bool chunkError = (mrResult == ATC_EXT_ERROR_CHUNK);
            if (chunkError)
                PRINT_INFO("audio chunk error, drain decoder before retry\n");
            else
                PRINT_ERROR("read audio source buffer failed:%d", mrResult);
            pthread_mutex_lock(&player->mutex_);
            if (player->seekInProgress_ && !player->seekAudioDone_) {
                player->seekAudioDone_ = true;
                PRINT_INFO("***seekAudioDone***\n");
                pthread_cond_broadcast(&player->cond_);
            }
            pthread_mutex_unlock(&player->mutex_);
            /* Same as the video reader: treat the error chunk as an EOS for this track and
               let the already queued audio drain out before requesting the seek(-2), so the
               retry does not flush away data that has not been rendered yet. */
            if (chunkError && !*ctx->stopRequested) {
                if (ctx->decoderReady) {
                    AudioDecoderCtx *decoderCtx = ctx->decoder != NULL ? ctx->decoder->context() : NULL;
                    if (decoderCtx != NULL) {
                        pthread_mutex_lock(&decoderCtx->lock);
                        decoderCtx->eos_done = 0;
                        pthread_mutex_unlock(&decoderCtx->lock);
                    }
                    PRINT_INFO("queue eos to decoder after chunk error\n");
                    ctx->eosQueued = audio_decoder_queue(ctx->decoder, NULL, 0, ctx->lastPts);
                    if (ctx->eosQueued && audio_wait_eos_done(ctx->decoder, 1000) != 0)
                        PRINT_ERROR("wait audio eos done error after chunk error");
                }
                chunkRetryPending = player->requestChunkErrorRetry();
                if (chunkRetryPending)
                    PRINT_INFO("audio chunk error, seek(-2) requested\n");
            }
            break;
        }
        if (sendBufInfo.size != 0) {
            pthread_mutex_lock(&player->mutex_);
            while (!player->seekInProgress_ && player->state_ != MediaPlayer::Playing
                    && !player->exitThreads_ && !*ctx->stopRequested) {
                pthread_cond_wait(&player->cond_, &player->mutex_);
            }
            if (player->exitThreads_ || *ctx->stopRequested) {
                pthread_mutex_unlock(&player->mutex_);
                break;
            }
            pthread_mutex_unlock(&player->mutex_);
            if (ctx->decoderReady) {
                PRINT_DEBUG("audio pts is %lld\n", sendBufInfo.ptsUs);
                audio_decoder_queue(ctx->decoder, (__u8*)sendBufInfo.data, sendBufInfo.size, sendBufInfo.ptsUs);
            }
            if (player->seekInProgress_ && !player->seekAudioDone_ && seekReadStarted) {
                seekReadStarted = false;
                pthread_mutex_lock(&player->mutex_);
                player->seekAudioDone_ = true;
                if (!player->seekVideoDone_) {
                    player->seekBaseUs_ = sendBufInfo.ptsUs;
                }
                pthread_cond_broadcast(&player->cond_);
                pthread_mutex_unlock(&player->mutex_);
                PRINT_INFO("audio seek first pts is %lld\n", sendBufInfo.ptsUs);
            }
            ctx->lastPts = sendBufInfo.ptsUs;
        }
        PRINT_DEBUG("status is %d, size is %d\n", sendBufInfo.status, sendBufInfo.size);
        if (sendBufInfo.status != ATC_EXT_OK && sendBufInfo.status != ATC_EXT_WOULD_BLOCK) {
            pthread_mutex_lock(&player->mutex_);
            if (player->seekInProgress_ && !player->seekAudioDone_) {
                player->seekAudioDone_ = true;
                pthread_cond_broadcast(&player->cond_);
            }
            pthread_mutex_unlock(&player->mutex_);
            if (ctx->decoderReady) {
                AudioDecoderCtx *decoderCtx = ctx->decoder != NULL ? ctx->decoder->context() : NULL;
                if (decoderCtx != NULL) {
                    pthread_mutex_lock(&decoderCtx->lock);
                    decoderCtx->eos_done = 0;
                    pthread_mutex_unlock(&decoderCtx->lock);
                }
                ctx->eosQueued = audio_decoder_queue(ctx->decoder, NULL, 0, sendBufInfo.ptsUs);
                PRINT_INFO("audio ctx->eosQueued:%d\n", ctx->eosQueued);
                if (ctx->eosQueued && audio_wait_eos_done(ctx->decoder, 1000) != 0)
                    PRINT_ERROR("wait audio eos done error");
            }
            break;
        }
    }

    pthread_mutex_lock(ctx->stateLock);
    if (!*ctx->stopRequested && !chunkRetryPending) {
        *ctx->eos = true;
        PRINT_INFO("audio eos\n");
    }
    *ctx->exited = true;
    pthread_mutex_unlock(ctx->stateLock);
    pthread_cond_broadcast(&player->cond_);
    ctx->lastPts = sendBufInfo.ptsUs;
}
