#ifndef ATC_MEDIAPLAYER_CLIENT_H
#define ATC_MEDIAPLAYER_CLIENT_H

#include <stddef.h>
#include <stdint.h>

typedef void (*MediaPlayerStateCallback)(int newState, void *userData);
typedef void (*MediaPlayerInfoCallback)(int infoType, int extra, void *userData);
typedef void (*MediaPlayerErrorCallback)(int errorType, int extra, void *userData);

class MediaPlayer {
public:
    enum media_play_state { PausedState, PlayingState, StoppedState, ErrorState };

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
    void seek(double positionMs, int mode = 0);

    void setStateCallback(MediaPlayerStateCallback callback, void *userData);
    void setInfoCallback(MediaPlayerInfoCallback callback, void *userData);
    void setErrorCallback(MediaPlayerErrorCallback callback, void *userData);

    int64_t getPosition();
    int64_t getDuration();

private:
    void *m_priv;
};

#endif
