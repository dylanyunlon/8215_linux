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
 * WARRANTIES OF MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE OR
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

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <signal.h>
#include <thread>
#include <unistd.h>
#include <atcmediaplayer.h>
#include <atcsurface.h>

static volatile sig_atomic_t gExitRequested = 0;
static std::atomic<bool> gPlaybackDone(false);
static std::atomic<bool> gDeleteReturned(false);

static void signalHandler(int signal)
{
    (void)signal;
    gExitRequested = 1;
}

static const char* infoTypeToString(int infoType)
{
    switch (infoType) {
    case MediaPlayer::FileSeekNotSupported:
        return "FileSeekNotSupported";
    case MediaPlayer::VideoDataError:
        return "VideoDataError";
    case MediaPlayer::AudioDataError:
        return "AudioDataError";
    default:
        return "UnknownInfo";
    }
}

static const char* errorTypeToString(int errorType)
{
    switch (errorType) {
    case MediaPlayer::UnknownError:
        return "UnknownError";
    case MediaPlayer::ServerDied:
        return "ServerDied";
    default:
        return "UnknownError";
    }
}

static const char* unsupportedInfoToString(int unsupportedInfo)
{
    switch (unsupportedInfo) {
    case MediaPlayer::CodeFileSeekNotSupported:
        return "CodeFileSeekNotSupported";
    case MediaPlayer::VideoResolutionNotSupported:
        return "VideoResolutionNotSupported";
    case MediaPlayer::VideoBitrateNotSupported:
        return "VideoBitrateNotSupported";
    case MediaPlayer::VideoFramerateNotSupported:
        return "VideoFramerateNotSupported";
    case MediaPlayer::VideoCodecNotSupported:
        return "VideoCodecNotSupported";
    case MediaPlayer::VideoProfilelevelNotSupported:
        return "VideoProfilelevelNotSupported";
    case MediaPlayer::VideoPreparserNotSupported:
        return "VideoPreparserNotSupported";
    case MediaPlayer::AudioBitRateNotSupported:
        return "AudioBitRateNotSupported";
    case MediaPlayer::AudioSamplerateNotSupported:
        return "AudioSamplerateNotSupported";
    case MediaPlayer::AudioCodecNotSupported:
        return "AudioCodecNotSupported";
    case MediaPlayer::AudioProfilelevelNotSupported:
        return "AudioProfilelevelNotSupported";
    case MediaPlayer::AudioChannelcntNotSupported:
        return "AudioChannelcntNotSupported";
    case MediaPlayer::AudioPreparserNotSupported:
        return "AudioPreparserNotSupported";
    default:
        return "UnknownUnsupportedInfo";
    }
}

static void stateCallback(int newState, void* userData)
{
    (void)userData;
    if (newState == MediaPlayer::ErrorState) {
        std::cout << "[Demo] Receive ErrorState, decoder or prepare failed" << std::endl;
        gPlaybackDone.store(true);
    } else if (newState == MediaPlayer::StoppedState) {
        gPlaybackDone.store(true);
    }
}

static const char* decoderErrorOpToString(int op)
{
    switch (op) {
    case DEC_ERR_OP_CREATE:       return "Create";
    case DEC_ERR_OP_CONFIGURE:    return "Configure";
    case DEC_ERR_OP_START:        return "Start";
    case DEC_ERR_OP_FLUSH:        return "Flush";
    case DEC_ERR_OP_QUEUE_INPUT:  return "QueueInput";
    default:                      return "Unknown";
    }
}

static void infoCallback(int infoType, int extra, void* userData)
{
    (void)userData;
    std::cout << "[Demo] Info notify: " << infoTypeToString(infoType) << "(" << infoType << ")";
    if (infoType == MediaPlayer::FileSeekNotSupported) {
        std::cout << ", unsupported=" << unsupportedInfoToString(extra) << "(" << extra << ")";
    } else if (infoType == MediaPlayer::VideoDataError || infoType == MediaPlayer::AudioDataError) {
        std::cout << ", unsupported=" << unsupportedInfoToString(extra) << "(" << extra << ")";
    } else {
        std::cout << ", extra=" << extra;
    }
    std::cout << std::endl;
}

static void errorCallback(int errorType, int extra, void* userData)
{
    (void)userData;
    std::cout << "[Demo] Error notify: " << errorTypeToString(errorType) << "(" << errorType << ")";
    int op = (extra >> 16) & 0xFFFF;
    int code = extra & 0xFFFF;
    std::cout << ", op=" << decoderErrorOpToString(op) << "(" << op << "), code=" << code;
    std::cout << std::endl;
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

static int runDeleteWhilePlayingTest(const char *filepath, int deleteDelayMs, int watchdogMs)
{
    gPlaybackDone.store(false);
    gDeleteReturned.store(false);

    std::cout << "[DeleteProbe] Create video surface" << std::endl;
    IAtcSurface *videoSurface = atc_createsurface(ATCSURF_TYPE_DEFAULT, 1024, 600, ATC_PIX_FMT_NV12M_PRIVATE1);
    if (videoSurface == NULL) {
        std::cerr << "[DeleteProbe] Failed to create video surface" << std::endl;
        return -1;
    }
    SurfaceGuard surfaceGuard(videoSurface);
    IAtcSurface_setLayerZOrder(videoSurface, 3);
    IAtcSurface_setWindow(videoSurface, 0, 0, 1024, 600);

    std::cout << "[DeleteProbe] Create MediaPlayer by new" << std::endl;
    MediaPlayer *player = new MediaPlayer();
    player->setStateCallback(stateCallback, NULL);
    player->setInfoCallback(infoCallback, NULL);
    player->setErrorCallback(errorCallback, NULL);

    if (!player->setVideoSurface(videoSurface)) {
        std::cerr << "[DeleteProbe] Failed to set video surface" << std::endl;
        delete player;
        return -1;
    }

    if (!player->setup()) {
        std::cerr << "[DeleteProbe] Setup failed" << std::endl;
        delete player;
        return -1;
    }

    std::cout << "[DeleteProbe] Open media: " << filepath << std::endl;
    if (!player->openUri(filepath)) {
        std::cerr << "[DeleteProbe] Open media failed" << std::endl;
        delete player;
        return -1;
    }

    std::cout << "[DeleteProbe] Start playback" << std::endl;
    player->play();
    std::this_thread::sleep_for(std::chrono::milliseconds(deleteDelayMs));

    std::thread watchdog([watchdogMs]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(watchdogMs));
        if (!gDeleteReturned.load()) {
            std::cerr << "[DeleteProbe] delete MediaPlayer did not return within " << watchdogMs << "ms" << std::endl;
            _exit(124);
        }
    });
    watchdog.detach();

    std::cout << "[DeleteProbe] Delete MediaPlayer without stop/reset" << std::endl;
    auto begin = std::chrono::steady_clock::now();
    delete player;
    auto end = std::chrono::steady_clock::now();
    gDeleteReturned.store(true);

    long elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(end - begin).count();
    std::cout << "[DeleteProbe] delete returned in " << elapsedMs << "ms" << std::endl;
    return 0;
}

int main(int argc, char* argv[])
{
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <media file> [seek_ms]" << std::endl;
        std::cerr << "       " << argv[0] << " --delete-while-playing <media file> [delete_delay_ms] [watchdog_ms]" << std::endl;
        return -1;
    }

    signal(SIGINT, signalHandler);
    signal(SIGTERM, signalHandler);

    if (std::strcmp(argv[1], "--delete-while-playing") == 0) {
        if (argc < 3) {
            std::cerr << "Usage: " << argv[0] << " --delete-while-playing <media file> [delete_delay_ms] [watchdog_ms]" << std::endl;
            return -1;
        }
        int deleteDelayMs = argc >= 4 ? std::atoi(argv[3]) : 500;
        int watchdogMs = argc >= 5 ? std::atoi(argv[4]) : 5000;
        if (deleteDelayMs < 0)
            deleteDelayMs = 0;
        if (watchdogMs <= 0)
            watchdogMs = 5000;
        return runDeleteWhilePlayingTest(argv[2], deleteDelayMs, watchdogMs);
    }

    const char* filepath = argv[1];
    __s64 seekUs = argc >= 3 ? static_cast<__s64>(std::strtoll(argv[2], NULL, 10)) : -1;

    std::cout << "[Demo] Create video surface" << std::endl;
    IAtcSurface *videoSurface = atc_createsurface(ATCSURF_TYPE_DEFAULT, 1024, 600, ATC_PIX_FMT_NV12M_PRIVATE1);
    if (videoSurface == NULL) {
        std::cerr << "[Demo] Failed to create video surface" << std::endl;
        return -1;
    }
    SurfaceGuard surfaceGuard(videoSurface);
    IAtcSurface_setLayerZOrder(videoSurface, 3);
    IAtcSurface_setWindow(videoSurface, 0, 0, 1024, 600);

    std::cout << "[Demo] Create MediaPlayer" << std::endl;
    MediaPlayer player;
    player.setStateCallback(stateCallback, NULL);
    player.setInfoCallback(infoCallback, NULL);
    player.setErrorCallback(errorCallback, NULL);

    if (!player.setVideoSurface(videoSurface)) {
        std::cerr << "[Demo] Failed to set video surface" << std::endl;
        return -1;
    }

    std::cout << "[Demo] Setup player" << std::endl;
    if (!player.setup()) {
        std::cerr << "[Demo] Setup failed" << std::endl;
        return -1;
    }

    std::cout << "[Demo] Open media: " << filepath << std::endl;
    if (!player.openUri(filepath)) {
        std::cerr << "[Demo] Open media failed" << std::endl;
        return -1;
    }

    __s64 durUs = player.getDuration();
    std::cout << "[Demo] Duration = " << durUs << "us" << std::endl;

    if (seekUs < 0)
        seekUs = durUs > 0 ? durUs / 2 : 10000;

    std::cout << "[Demo] Start playback, press Ctrl+C to stop" << std::endl;
    player.play();
#if 1
    if (waitSeconds(5)) {
        std::cout << "[Demo] Pause playback" << std::endl;
        player.pause();
    }
	

    if (waitSeconds(5)) {
        std::cout << "[Demo] Seek to " << seekUs << "us" << std::endl;
        player.seek(seekUs/1000);
    }
	

    //if (waitSeconds(3)) {
        std::cout << "[Demo] Resume playback" << std::endl;
        player.resume();
    //}
#endif
    while (!gExitRequested && !gPlaybackDone.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        if (gExitRequested || gPlaybackDone.load())
            break;
        __s64 posMs = player.getPosition();
        __s64 durationMs = player.getDuration() / 1000;
        std::cout << "[Demo] Current Position = " << posMs << "ms / " << durationMs << "ms" << std::endl;
    }

    if (gExitRequested) {
        std::cout << "[Demo] Stop playback by signal" << std::endl;
        player.stop();
    } else if (gPlaybackDone.load()) {
        std::cout << "[Demo] Playback ended, calling stop to ensure cleanup" << std::endl;
        player.stop();
    } else {
        std::cout << "[Demo] Playback finished" << std::endl;
    }

    std::cout << "[Demo] Test finished" << std::endl;
    return 0;
}
