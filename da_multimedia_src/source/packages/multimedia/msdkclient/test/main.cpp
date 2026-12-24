/*
 * Cross-process playback demo for the mediaplayerserver daemon.
 *
 * Unlike the in-process demo (mediaplayerserver/test/), this one links
 * against libmsdkclient.so and talks to the mediaplayerserver daemon via
 * abstract unix socket IPC.  The MediaPlayer API surface is identical, so
 * the usage pattern mirrors the in-process demo – only the library and
 * the runtime dependency differ.
 *
 * Prerequisite: the mediaplayerserver daemon must be running
 * (e.g. /etc/init.d/mediaplayer_start.sh start) before launching this demo.
 *
 * Usage: atcmediaplaydemo_ipc <media file> [seek_ms]
 */

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <signal.h>
#include <thread>

#include <atcmediaplayer.h>
#include <atcsurface.h>

static volatile sig_atomic_t gExitRequested = 0;
static std::atomic<bool> gPlaybackDone(false);

static void signalHandler(int signal)
{
    (void)signal;
    gExitRequested = 1;
}

static const char* stateToString(int newState)
{
    switch (newState) {
    case MediaPlayer::PausedState:  return "PausedState";
    case MediaPlayer::PlayingState: return "PlayingState";
    case MediaPlayer::StoppedState: return "StoppedState";
    case MediaPlayer::ErrorState:   return "ErrorState";
    default:                        return "UnknownState";
    }
}

static const char* infoTypeToString(int infoType)
{
    switch (infoType) {
    case MediaPlayer::FileSeekNotSupported:     return "FileSeekNotSupported";
    case MediaPlayer::VideoDataError:           return "VideoDataError";
    case MediaPlayer::AudioDataError:          return "AudioDataError";
    default:                                    return "UnknownInfo";
    }
}

static void stateCallback(int newState, void* userData)
{
    (void)userData;
    std::cout << "[DemoIPC] State changed: " << stateToString(newState)
              << "(" << newState << ")" << std::endl;
    if (newState == MediaPlayer::ErrorState) {
        std::cout << "[DemoIPC] ErrorState, playback aborted" << std::endl;
        gPlaybackDone.store(true);
    } else if (newState == MediaPlayer::StoppedState) {
        gPlaybackDone.store(true);
    }
}

static void infoCallback(int infoType, int extra, void* userData)
{
    (void)userData;
    std::cout << "[DemoIPC] Info: " << infoTypeToString(infoType)
              << "(" << infoType << "), extra=" << extra << std::endl;
}

static bool waitSeconds(int seconds)
{
    for (int i = 0; i < seconds * 10; i++) {
        if (gExitRequested || gPlaybackDone.load())
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return true;
}

class SurfaceGuard {
public:
    explicit SurfaceGuard(IAtcSurface *surface) : surface_(surface) {}
    ~SurfaceGuard()
    {
        if (surface_ != NULL) {
            IAtcSurface_setLayerZOrder(surface_, 0);
            IAtcSurface_release(surface_);
            surface_ = NULL;
        }
    }
private:
    IAtcSurface *surface_;
};

int main(int argc, char* argv[])
{
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <media file> [seek_ms]" << std::endl;
        std::cerr << "Note: mediaplayerserver daemon must be running." << std::endl;
        return -1;
    }

    signal(SIGINT, signalHandler);
    signal(SIGTERM, signalHandler);

    const char* filepath = argv[1];
    __s64 seekMs = argc >= 3 ? static_cast<__s64>(std::strtoll(argv[2], NULL, 10)) : -1;

    /* 1. create a local video surface in this (app) process.
     *    The dma-buf fd behind it will be handed over to the
     *    mediaplayerserver daemon via SCM_RIGHTS + native data. */
    std::cout << "[DemoIPC] Create video surface" << std::endl;
    IAtcSurface *videoSurface = atc_createsurface(ATCSURF_TYPE_DEFAULT,
        1024, 600, ATC_PIX_FMT_NV12M_PRIVATE1);
    if (videoSurface == NULL) {
        std::cerr << "[DemoIPC] Failed to create video surface" << std::endl;
        return -1;
    }
    SurfaceGuard surfaceGuard(videoSurface);
    IAtcSurface_setLayerZOrder(videoSurface, 3);
    IAtcSurface_setWindow(videoSurface, 0, 0, 1024, 600);

    /* 2. create the proxy MediaPlayer (talks to mediaplayerserver via socket IPC) */
    std::cout << "[DemoIPC] Create MediaPlayer (proxy)" << std::endl;
    MediaPlayer player;
    player.setStateCallback(stateCallback, NULL);
    player.setInfoCallback(infoCallback, NULL);

    /* 3. setup() opens a session with the daemon (newplayer CMD over socket) */
    std::cout << "[DemoIPC] Setup player session" << std::endl;
    if (!player.setup()) {
        std::cerr << "[DemoIPC] Setup failed – is mediaplayerserver running?" << std::endl;
        return -1;
    }

    /* 4. hand the surface over to the daemon (fd via unix socket +
     *    native data via socket IPC) */
    std::cout << "[DemoIPC] Set video surface (cross-process)" << std::endl;
    if (!player.setVideoSurface(videoSurface)) {
        std::cerr << "[DemoIPC] Failed to set video surface" << std::endl;
        return -1;
    }

    /* 5. open and play */
    std::cout << "[DemoIPC] Open media: " << filepath << std::endl;
    if (!player.openUri(filepath)) {
        std::cerr << "[DemoIPC] Open media failed" << std::endl;
        return -1;
    }

    __s64 durMs = player.getDuration();
    std::cout << "[DemoIPC] Duration = " << durMs << "ms" << std::endl;

    if (seekMs < 0)
        seekMs = durMs > 0 ? durMs / 2 : 10000;

    std::cout << "[DemoIPC] Start playback, press Ctrl+C to stop" << std::endl;
    player.play();

    if (waitSeconds(5)) {
        std::cout << "[DemoIPC] Pause playback" << std::endl;
        player.pause();
    }
    if (waitSeconds(5)) {
        std::cout << "[DemoIPC] Seek to " << seekMs << "ms" << std::endl;
        player.seek((double)seekMs);
    }
    std::cout << "[DemoIPC] Resume playback" << std::endl;
    player.resume();

    while (!gExitRequested && !gPlaybackDone.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        if (gExitRequested || gPlaybackDone.load())
            break;
        __s64 posMs = player.getPosition();
        __s64 durationMs = player.getDuration();
        std::cout << "[DemoIPC] Position = " << posMs << "ms / "
                  << durationMs << "ms" << std::endl;
    }

    if (gExitRequested) {
        std::cout << "[DemoIPC] Stop playback by signal" << std::endl;
        player.stop();
    } else {
        std::cout << "[DemoIPC] Playback ended" << std::endl;
        player.stop();
    }

    std::cout << "[DemoIPC] Test finished" << std::endl;
    return 0;
}
