#ifndef ATC_PLAYER_DECODER_H
#define ATC_PLAYER_DECODER_H

#include <linux/types.h>
#include <pthread.h>
#include <string>
#include "avcodec.h"
#include "AtcExtractor.h"
#include "AHandler.h"
#include "ALooper.h"
#include "async_queue.h"

struct _IAtcSurface;
typedef struct _IAtcSurface IAtcSurface;
class TimeSource;
class AtcAudioDecoder;
class MediaPlayer;
class AHandler;

// Decoder error operation types
enum DecoderErrorOp {
    DEC_ERR_OP_CREATE = 0,
    DEC_ERR_OP_CONFIGURE,
    DEC_ERR_OP_START,
    DEC_ERR_OP_FLUSH,
    DEC_ERR_OP_QUEUE_INPUT,
    DEC_ERR_OP_ERR_STREAM,
};

// Message "what" for decoder error notification posted to MediaPlayer's notify handler.
// Must match MediaPlayer::kWhatDecoderError.
static const uint32_t kWhatError = 3;

struct AudioDecoderCtx {
    AVCodec *decoder;
    AVCodecBuffer *eosBuffer;
    pthread_mutex_t lock;
    int error_seen;
    int eos_done;
    int has_video;
    int started;
    bool stop_requested;
};

struct VideoReaderCtx {
    MediaPlayer  *player;
    AtcExtractor *extractor;
    size_t        trackIndex;
    bool *eos;
    bool *stopRequested;
    bool *exited;
    bool eosQueued;
    __s64 lastPts;
    pthread_mutex_t *stateLock;
};

struct AudioReaderCtx {
    MediaPlayer     *player;
    AtcExtractor    *extractor;
    size_t           trackIndex;
    AtcAudioDecoder *decoder;
    bool decoderReady;
    bool *eos;
    bool *stopRequested;
    bool *exited;
    bool eosQueued;
    __s64 lastPts;
    pthread_mutex_t *stateLock;
};

enum {
    kWhatInit,
    kWhatConfigure,
    kWhatInputBufferAvailable,
    kWhatOutputBufferAvailable,
};

class AtcDecoderBase {
public:
    virtual ~AtcDecoderBase() {}

    virtual bool start() = 0;
    virtual void stop() = 0;
    virtual void release() = 0;
    virtual bool flush() = 0;
    virtual bool pause() = 0;
    virtual bool resume() = 0;
    virtual AVCodec *codec() const = 0;
};

class AtcVideoDecoder : public AtcDecoderBase, public AHandler {
public:
    AtcVideoDecoder();
    virtual ~AtcVideoDecoder();

    bool configure(const std::string& mime, __u32 width, __u32 height, __u32 framerate, __u32 composeau,
        IAtcSurface *surface, TimeSource *clock);

    virtual bool start();
    virtual void stop();
    virtual void release();
    virtual bool flush();
    virtual bool pause();
    virtual bool resume();
    virtual AVCodec *codec() const;

    bool queueInputBuffer(__u8 *data, __u32 len, int64_t pts, bool isCsd = false);
    bool releaseOutputBuffer(AVCodecBuffer *buffer, bool render = true);
    int waitEosDone(int timeoutMs);
    void setStopRequested(bool requested);
    bool waitUs(__s64 timeoutUs);

    void setNotifyHandler(AHandler *handler) { notifyHandler_ = handler; }

    // Reader thread management
    bool startReader(VideoReaderCtx *ctx);
    void joinReader();
    bool readerStarted() const { return mReaderStarted; }
    /* Returns the internal reader context. After joinReader(), callers can read
       fields (e.g. eosQueued, lastPts) updated by the reader thread, since
       startReader() stores a copy of the passed-in ctx. */
    const VideoReaderCtx &readerCtx() const { return mVideoCtx; }

protected:
    virtual void onMessageReceived(AMessage *msg);
    static void onVideoInputBufferAvailable(void *inst, AVCodecBuffer *codecBuffer);
    static void onVideoOutputBufferAvailable(void *inst, AVCodecBuffer *codecBuffer);
    static void onVideoError(void *inst, int errorCode);

private:
    AVCodec *codec_;
    BufferCallback *callback_;
    bool started_;
    ALooper *mLooper;
    AHandler *notifyHandler_;
    AsyncQueue *videoInputBufferQ_;

    // Reader thread
    static void *readerThreadEntry(void *arg);
    void videoReaderLoop(VideoReaderCtx *ctx);
    pthread_t mReaderThread;
    bool mReaderStarted;
    VideoReaderCtx mVideoCtx;

    // Decoder sync state (EOS drain / stop / flush) - guarded by mStateLock.
    // mStateCond is broadcast on any flag change to wake waitEosDone()/waitUs().
    pthread_mutex_t mStateLock;
    pthread_cond_t mStateCond;
    bool mEosDone;
    bool mStopRequested;
    // Flushing guard: set true by flush(), cleared by start(). While true, the looper
    // skips renderVideoFrame (and thus waitUs) and returns output buffers immediately so
    // codec_->start() after a seek flush can reclaim all buffers without deadlock.
    bool mFlushing;
};

class AtcAudioDecoder : public AtcDecoderBase, public AHandler {
public:
    AtcAudioDecoder();
    virtual ~AtcAudioDecoder();

    bool configure(AudioDecoderCtx *ctx, const char *mime, bool hasVideo, void *decInfo, __u32 decInfoLen);
    virtual bool start();
    virtual void stop();
    virtual void release();
    virtual bool flush();
    virtual bool pause();
    virtual bool resume();
    virtual AVCodec *codec() const;

    bool seekWithFlush(__s64 seekTimeUs, bool alreadyPaused, bool resumeAfterSeek);
    bool queueInput(__u8 *data, __u32 len, __s64 pts);
    int waitEosDone(int timeoutMs);
    void setStopRequested(bool requested);
    void setHasVideo(bool hasVideo);
    AudioDecoderCtx *context();
    bool started() const;

    void setNotifyHandler(AHandler *handler) { notifyHandler_ = handler; }

    // Reader thread management
    bool startReader(AudioReaderCtx *ctx);
    void joinReader();
    bool readerStarted() const { return mReaderStarted; }
    /* Returns the internal reader context. After joinReader(), callers can read
       fields (e.g. eosQueued, lastPts) updated by the reader thread, since
       startReader() stores a copy of the passed-in ctx. */
    const AudioReaderCtx &readerCtx() const { return mAudioCtx; }

protected:
    virtual void onMessageReceived(AMessage *msg);
    static void onAudioError(void *inst, int errorCode);

private:
    AudioDecoderCtx *ctx_;
    BufferCallback *callback_;
    ALooper *mLooper;
    AHandler *notifyHandler_;

    // Reader thread
    static void *readerThreadEntry(void *arg);
    void audioReaderLoop(AudioReaderCtx *ctx);
    pthread_t mReaderThread;
    bool mReaderStarted;
    AudioReaderCtx mAudioCtx;
};

#endif
