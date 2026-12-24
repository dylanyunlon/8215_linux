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

#ifndef ATC_GSTREAMERPLAYER_H
#define ATC_GSTREAMERPLAYER_H

#include <linux/types.h>
#include <pthread.h>
#include <stddef.h>
#include "AtcExtractor.h"
#include "atcplayerdecoder.h"
#include "AHandler.h"
#include "ALooper.h"
#include "AMessage.h"
#include <mutex>
#include <string>

struct _IAtcSurface;
class AVCodec;
class AVCodecBuffer;
class BufferCallback;
class TimeSource;
class AtcRenderer;
class AtcVideoDecoder;
class AtcAudioDecoder;

// Forward declaration
struct AsyncQueue;
struct ReaderRuntimeState;
class MediaPlayer;

// State change callback function type (must be outside class for proper linkage)
typedef void (*MediaPlayerStateCallback)(int newState, void* userData);
typedef void (*MediaPlayerInfoCallback)(int infoType, int extra, void* userData);
typedef void (*MediaPlayerErrorCallback)(int errorType, int extra, void* userData);

class MediaPlayer {
public:

    friend class AtcVideoDecoder;
    friend class AtcAudioDecoder;

    enum media_play_state {
        PausedState,    /* it is ready to play or process data, or the pause function is called*/
        PlayingState,   /* it is playing or processing data */
        StoppedState,   /* No media to play, or if the stop function is called, it will go to this state */
        ErrorState,     /* Error State, any operation will be error while in this state */
    };

    enum media_info_type {
        FileSeekNotSupported,
        VideoDataError,
        AudioDataError,
        /* the parser finished repositioning, reported for every completed seek
           so that the caller can resume reporting the playback position */
        SeekComplete,
    };
    enum media_error_type {
        UnknownError,
        ServerDied,
    };

    enum media_stream_unsupported_info_type {
        CodeFileSeekNotSupported,
        VideoResolutionNotSupported,
        VideoBitrateNotSupported,
        VideoFramerateNotSupported,
        VideoCodecNotSupported,
        VideoProfilelevelNotSupported,
        VideoPreparserNotSupported,
        AudioBitRateNotSupported,
        AudioSamplerateNotSupported,
        AudioCodecNotSupported,
        AudioProfilelevelNotSupported,
        AudioChannelcntNotSupported,
        AudioPreparserNotSupported,
    };

	MediaPlayer();
	~MediaPlayer();
	bool setVideoSurface(void *surface);
	bool setup();
	bool openUri(const char *uri);
	// Load and start playing a TS file
	void play();
	// Pause playback
	void pause();
	// resume playback
	void resume();
	// Stop playback
	void stop();
	void reset();
	// Seek to position (milliseconds)
	// mode: 0=ATC_EXT_SEEK_PREVIOUS_SYNC, 1=NEXT_SYNC, 2=CLOSEST_SYNC, 3=CLOSEST
	void seek(double positionMs, int mode = 0);
	bool requestChunkErrorRetry();
	// Set state change callback
	void setStateCallback(MediaPlayerStateCallback callback, void* userData);
    void setInfoCallback(MediaPlayerInfoCallback callback, void* userData);
    void setErrorCallback(MediaPlayerErrorCallback callback, void* userData);
    // Set a callback to report progress (position, duration)
    //void setProgressCallback(std::function<void(double, double)> cb);
    // Query current position and duration
    __s64 getPosition();
    __s64 getDuration();
    void parserThreadFunc();
    void startClockIfNeeded(__s64 pts);
private:
	enum State {
		Stopped,
		Playing,
		Paused,
		Error
	} state_;

    enum {
        kWhatStateChanged    = 1,
        kWhatInfo            = 2,
        kWhatError    = 3,
    };
    class NotifyHandler : public AHandler {
    public:
        NotifyHandler(ALooper *looper, MediaPlayer *player) : AHandler(looper), mPlayer(player) {}
    protected:
        virtual void onMessageReceived(AMessage *msg);
    private:
        MediaPlayer *mPlayer;
    };
    bool audio_decoder_init(const char *mime, bool hasVideo,
        void *decInfo, __u32 decInfoLen);
    void audio_decoder_deinit();

	// Worker threads
	AtcExtractor *extractor_;
	AtcRenderer *renderer_;
	AtcVideoDecoder *videoDecoder_;
	AtcAudioDecoder *audioDecoder_;
	media_play_state  m_playState;
	bool startThreads();
	void joinThreads();
	std::string filepath_;
	bool exitThreads_;
	bool hasVideo;
	__s64 currentPositionMs_;
	bool videoDecoderReady_;
	std::string videoMime_;
	__u32 videoWidth_;
	__u32 videoHeight_;
	__u32 frameRate_;
	__u32 composeAu_;
    __u32 mediaCapabilities_;
    size_t videoTrackIndex_;
    size_t audioTrackIndex_;
    int64_t durationUs_;
	// Seek control
	bool seekRequested_;
	__s64 seekPositionMs_;
	int seekMode_;
	bool seekInProgress_;
	bool pendingInitialSeek_;
	bool seekVideoPending_;
	bool seekAudioPending_;
	bool seekVideoDone_;
	bool seekAudioDone_;
	bool seekClockStartPending_;
	__u32 seekGeneration_;
	__s64 seekTargetUs_;
	__s64 seekBaseUs_;
	__s64 seekVideoFirstPtsUs_;
	int chunkErrorRetryCount_;
	__s64 chunkErrorLastPtsUs_;
	// Thread synchronization
	pthread_mutex_t mutex_;
	pthread_cond_t cond_;
	//std::condition_variable cv_;
	pthread_t parserThread_;
	//pthread_t decoderThread_;
	_IAtcSurface *video_surface;
    struct AudioDecoderCtx audioDecoderCtx;

    // State callback related members
    MediaPlayerStateCallback m_stateCallback;
    MediaPlayerInfoCallback m_infoCallback;
    MediaPlayerErrorCallback m_errorCallback;
    void* m_callbackUserData;
    void* m_infoCallbackUserData;
    void* m_errorCallbackUserData;

    ALooper *notifyLooper_;
    NotifyHandler *notifyHandler_;

    bool videoStreamError_;
    bool audioStreamError_;
    bool videoStreamEverErrored_;
    bool audioStreamEverErrored_;

    bool updateVideoStreamInfo(const AtcExtTrackMeta *videoMeta);
    bool prepareVideoDecoder();
    bool loadPlaybackStreams(AtcExtFileMeta *fileMeta, AtcExtTrackMeta *videoMeta,
        AtcExtTrackMeta *audioMeta, bool *hasAudio, bool *videoEos, bool *audioEos);
    bool preparePlaybackDecoders(bool *hasAudio, bool *videoEos, bool *audioEos,
        bool *audioDecoderReady, const AtcExtTrackMeta *audioMeta);
    bool startPlaybackTracks(const AtcExtTrackMeta *videoMeta, bool *hasAudio, bool *audioEos);
    void seekAudioDecoderAfterVideo(__s64 seekTimeUs, bool seekResumeAfter, bool seekAlreadyPaused,
        bool *audioPausedByPlayer);
    void finishSeekState(bool hasVideo, bool hasAudio, bool audioDecoderReady,
        bool *audioPausedByPlayer, bool *seekResumeAfter);
    void stopAndJoinReaders(bool hasVideo, bool hasAudio,
        ReaderRuntimeState *videoReader, ReaderRuntimeState *audioReader,
        bool *videoInputQueueDisabledOnExit, bool stoppedByRequest,
        bool *completedNaturally);
    void cleanupDecoderAndSource(bool *audioDecoderReady);
    void sendVideoCsdIfNeeded(const AtcExtTrackMeta *videoMeta);

    // Seek coordination helpers
    bool startSourceTrack(bool audio);
    void stopSourceTrack(bool audio);
    void initReaderRuntimeState(ReaderRuntimeState *state, bool eos);
    void requestReadersStopForSeek(ReaderRuntimeState *videoReader, ReaderRuntimeState *audioReader);
    bool waitReadersExitForSeek(ReaderRuntimeState *videoReader, ReaderRuntimeState *audioReader);
    void stopSourceTracksForSeek(bool hasVideo, bool hasAudio);
    void restartSourceTracksForSeek(bool hasVideo, bool hasAudio);
    void resetReaderStateAfterSeek(bool hasVideo, bool hasAudio, ReaderRuntimeState *videoReader,
        ReaderRuntimeState *audioReader, VideoReaderCtx *videoCtx, AudioReaderCtx *audioCtx);
    void restartVideoDecoderForSeek();
    void waitVideoSeekFirstAu(bool hasVideo, const ReaderRuntimeState *videoReader, __s64 seekTargetUs);
    void waitAudioSeekFirstAu(bool hasAudio);
    static void *parserThreadEntry(void *args);
    void updateMediaCapabilities(const AtcExtFileMeta *fileMeta);
    void checkMediaCapabilities();

    // Internal function to notify state changes
    void notifyStateChanged(media_play_state newState);
    void notifyInfo(media_info_type infoType, int extra);
    void notifyError(media_error_type errorType, int extra);
};



#endif // ATC_GSTREAMERPLAYERSESSION_H
