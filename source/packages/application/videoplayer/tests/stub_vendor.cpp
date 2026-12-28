#include <atomic>
#include <functional>
#include <stdio.h>
#include <chrono>
#include <mutex>
#include <string.h>
#include <string>
#include <thread>
#include <vector>

#include "atcmediaplayer.h"
#include "fake_vendor.h"

namespace {

FakeVendor g_fv;
std::mutex g_mtx;

struct Priv {
    MediaPlayerStateCallback scb;
    void *sud;
    MediaPlayerInfoCallback icb;
    void *iud;
    MediaPlayerErrorCallback ecb;
    void *eud;
    std::vector<std::thread> threads;
    std::atomic<int> alive;
};

Priv *g_last = nullptr;

void later(Priv *pv, int delay_ms, std::function<void()> fn)
{
    pv->threads.emplace_back([pv, delay_ms, fn] {
        std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        if (pv->alive.load()) fn();
    });
}

}

extern "C" FakeVendor *fake_vendor(void) { return &g_fv; }

extern "C" void fake_vendor_reset(void)
{
    std::lock_guard<std::mutex> g(g_mtx);
    memset(&g_fv, 0, sizeof(g_fv));
    g_fv.setup_ok = 1;
    g_fv.surface_ok = 1;
    g_fv.open_ok = 1;
    g_fv.play_mode = FAKE_PLAY_OK;
    g_fv.play_delay_ms = 10;
    g_fv.seek_delay_ms = 20;
    g_fv.duration_us = 120000000LL;
    g_fv.error_info_type = 1;
    g_fv.error_extra = 4;
    g_fv.video_err_after_ms = -1;
    g_fv.video_err_extra = 65535;
}

__attribute__((constructor)) static void fake_vendor_autoinit(void) { fake_vendor_reset(); }

extern "C" void fake_vendor_emit_state(int state)
{
    Priv *pv = g_last;
    if (pv && pv->scb) pv->scb(state, pv->sud);
}

extern "C" void fake_vendor_emit_info(int type, int extra)
{
    Priv *pv = g_last;
    if (pv && pv->icb) pv->icb(type, extra, pv->iud);
}

extern "C" void fake_vendor_emit_error(int type, int extra)
{
    Priv *pv = g_last;
    if (pv && pv->ecb) pv->ecb(type, extra, pv->eud);
}

MediaPlayer::MediaPlayer()
{
    Priv *pv = new Priv();
    pv->scb = nullptr;
    pv->icb = nullptr;
    pv->ecb = nullptr;
    pv->sud = pv->iud = pv->eud = nullptr;
    pv->alive = 1;
    m_priv = pv;
    g_last = pv;
    g_fv.live_players++;
}

MediaPlayer::~MediaPlayer()
{
    Priv *pv = (Priv *)m_priv;
    pv->alive = 0;
    for (auto &t : pv->threads) t.join();
    if (g_last == pv) g_last = nullptr;
    g_fv.live_players--;
    delete pv;
}

bool MediaPlayer::setup() { return g_fv.setup_ok != 0; }

bool MediaPlayer::setVideoSurface(void *surface)
{
    g_fv.surface_calls++;
    return g_fv.surface_ok && surface;
}

bool MediaPlayer::openUri(const char *uri)
{
    g_fv.open_calls++;
    snprintf(g_fv.last_uri, sizeof(g_fv.last_uri), "%s", uri);
    if (!g_fv.open_ok) return false;
    if (g_fv.video_err_in_open) {
        Priv *pv = (Priv *)m_priv;
        if (pv->icb) pv->icb(1, g_fv.video_err_extra, pv->iud);
    }
    if (g_fv.open_needs_scheme && strncmp(uri, "file://", 7) != 0) return false;
    return true;
}

void MediaPlayer::play()
{
    Priv *pv = (Priv *)m_priv;
    g_fv.play_calls++;
    int mode = g_fv.play_mode;
    int d = g_fv.play_delay_ms;
    int it = g_fv.error_info_type, ex = g_fv.error_extra;
    if (g_fv.video_err_after_ms >= 0) {
        int ve = g_fv.video_err_extra;
        later(pv, g_fv.video_err_after_ms, [pv, ve] { if (pv->icb) pv->icb(1, ve, pv->iud); });
    }
    if (mode == FAKE_PLAY_OK) {
        later(pv, d, [pv] { if (pv->scb) pv->scb(PlayingState, pv->sud); });
    } else if (mode == FAKE_PLAY_ERROR_INFO) {
        later(pv, d, [pv, it, ex] { if (pv->icb) pv->icb(it, ex, pv->iud); if (pv->scb) pv->scb(ErrorState, pv->sud); });
    } else if (mode == FAKE_PLAY_ERROR_STATE) {
        later(pv, d, [pv] { if (pv->scb) pv->scb(ErrorState, pv->sud); });
    } else if (mode == FAKE_PLAY_STOPPED_EARLY) {
        later(pv, d + 2000, [pv] { if (pv->scb) pv->scb(StoppedState, pv->sud); });
    }
}

void MediaPlayer::pause()
{
    Priv *pv = (Priv *)m_priv;
    g_fv.pause_calls++;
    later(pv, 5, [pv] { if (pv->scb) pv->scb(PausedState, pv->sud); });
}

void MediaPlayer::resume()
{
    Priv *pv = (Priv *)m_priv;
    g_fv.resume_calls++;
    later(pv, 5, [pv] { if (pv->scb) pv->scb(PlayingState, pv->sud); });
}

void MediaPlayer::stop()
{
    Priv *pv = (Priv *)m_priv;
    g_fv.stop_calls++;
    later(pv, 5, [pv] { if (pv->scb) pv->scb(StoppedState, pv->sud); });
}

void MediaPlayer::reset() { g_fv.reset_calls++; }

void MediaPlayer::seek(double positionMs, int)
{
    Priv *pv = (Priv *)m_priv;
    g_fv.seek_calls++;
    g_fv.last_seek_ms = positionMs;
    if (g_fv.seek_unsupported_info) {
        later(pv, 5, [pv] { if (pv->icb) pv->icb(0, 0, pv->iud); });
        return;
    }
    if (g_fv.seek_delay_ms >= 0)
        later(pv, g_fv.seek_delay_ms, [pv] { if (pv->icb) pv->icb(3, 0, pv->iud); });
}

void MediaPlayer::setStateCallback(MediaPlayerStateCallback cb, void *ud)
{
    Priv *pv = (Priv *)m_priv;
    pv->scb = cb;
    pv->sud = ud;
}

void MediaPlayer::setInfoCallback(MediaPlayerInfoCallback cb, void *ud)
{
    Priv *pv = (Priv *)m_priv;
    pv->icb = cb;
    pv->iud = ud;
}

void MediaPlayer::setErrorCallback(MediaPlayerErrorCallback cb, void *ud)
{
    Priv *pv = (Priv *)m_priv;
    pv->ecb = cb;
    pv->eud = ud;
}

int64_t MediaPlayer::getPosition() { return 0; }
int64_t MediaPlayer::getDuration() { return g_fv.duration_us; }
