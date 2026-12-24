/*
 * Client-side proxy for the mediaplayerserver daemon.
 *
 * Mirrors the public interface of the in-process MediaPlayer so that
 * applications can switch from the in-process library (libatcmediaplayer.so)
 * to the cross-process library (libmsdkclient.so) with no source changes.
 *
 * Each method is translated into a CMessage request sent over an abstract
 * unix socket (multimedia/ipc MpsIpcClient) to the mediaplayerserver daemon.
 * Asynchronous events (state changes, info notifications) arrive as
 * indications on the same socket and are forwarded to the callbacks
 * registered via setStateCallback / setInfoCallback.
 *
 * The enum values below MUST stay byte-for-byte identical to the
 * server-side MediaPlayer (mediaplayerserver/include/atcmediaplayer.h):
 * the server forwards the raw enum int over the socket indication, and the
 * app compares by enum name -- so the numeric values on both sides must
 * match.
 */
#ifndef ATC_MEDIAPLAYER_CLIENT_H
#define ATC_MEDIAPLAYER_CLIENT_H

#include <linux/types.h>
#include <stddef.h>

/* State change callback function type (matches the server-side MediaPlayer) */
typedef void (*MediaPlayerStateCallback)(int newState, void* userData);
typedef void (*MediaPlayerInfoCallback)(int infoType, int extra, void* userData);
typedef void (*MediaPlayerErrorCallback)(int errorType, int extra, void* userData);

class MediaPlayer {
public:
    enum media_play_state {
        PausedState,
        PlayingState,
        StoppedState,
        ErrorState,
    };

    /* Mirrors server-side MediaPlayer::media_info_type.
     * Values are forwarded verbatim by the daemon; do not renumber. */
    enum media_info_type {
        FileSeekNotSupported,
        VideoDataError,
        AudioDataError,
        /* the parser finished repositioning, reported for every completed
         * seek so that the caller can resume reporting the playback
         * position. Carried by the daemon via MPS_IND_INFO_NOTIFY with
         * infoType == SeekComplete. */
        SeekComplete,
    };

    /* Mirrors server-side MediaPlayer::media_error_type. */
    enum media_error_type {
        UnknownError,
        ServerDied,
    };

    /* Mirrors server-side MediaPlayer::media_stream_unsupported_info_type.
     * Carried in the `extra` argument of an AudioDataError/VideoDataError
     * info callback when extra <= 12. */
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
    void play();
    void pause();
    void resume();
    void stop();
    void reset();
    /* Seek to position (milliseconds).
     * mode: 0=PREVIOUS_SYNC, 1=NEXT_SYNC, 2=CLOSEST_SYNC, 3=CLOSEST
     * (matches the server-side default of 0). */
    void seek(double positionMs, int mode = 0);

    void setStateCallback(MediaPlayerStateCallback callback, void* userData);
    void setInfoCallback(MediaPlayerInfoCallback callback, void* userData);
    void setErrorCallback(MediaPlayerErrorCallback callback, void* userData);

    __s64 getPosition();
    __s64 getDuration();

private:
    void *m_priv;   /* MediaPlayerPrivate (pImpl) */
};

#endif /* ATC_MEDIAPLAYER_CLIENT_H */
