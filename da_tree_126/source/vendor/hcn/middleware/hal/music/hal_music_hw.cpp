#include "hal_music_priv.h"

#if HAL_MUSIC_HW

#include "atcmediaplayer.h"

#include <atomic>
#include <new>
#include <string>
#include <type_traits>
#include <utility>

namespace hwapi {
template <typename P>
auto can_play_path(int) -> decltype(std::declval<P&>().play(std::declval<const std::string&>()), std::true_type());
template <typename P>
std::false_type can_play_path(...);
}

typedef decltype(hwapi::can_play_path<MediaPlayer>(0)) HwPlayPathSupport;

template <typename P>
static inline void hw_play_path(P* p, const std::string& path, std::true_type) { p->play(path); }
template <typename P>
static inline void hw_play_path(P*, const std::string&, std::false_type) {}

struct hal_music_be {
    MediaPlayer* player;
    hal_music_sink_t sink;
    std::atomic<bool> stopRequested;
    std::atomic<int> state;
};

static void on_media_state(int st, void* user)
{
    hal_music_be* be = static_cast<hal_music_be*>(user);
    if (!be || !be->sink.emit) return;
    if (st == MediaPlayer::PlayingState) {
        be->state.store(HAL_MUSIC_ST_PLAYING);
        be->sink.emit(HAL_MUSIC_EV_STATE, HAL_MUSIC_ST_PLAYING, be->sink.user);
    } else if (st == MediaPlayer::PausedState) {
        be->state.store(HAL_MUSIC_ST_PAUSED);
        be->sink.emit(HAL_MUSIC_EV_STATE, HAL_MUSIC_ST_PAUSED, be->sink.user);
    } else if (st == MediaPlayer::StoppedState) {
        be->state.store(HAL_MUSIC_ST_STOPPED);
        be->sink.emit(HAL_MUSIC_EV_STATE, HAL_MUSIC_ST_STOPPED, be->sink.user);
        if (!be->stopRequested.exchange(false)) be->sink.emit(HAL_MUSIC_EV_FINISHED, 0, be->sink.user);
    } else if (st == MediaPlayer::ErrorState) {
        be->state.store(HAL_MUSIC_ST_STOPPED);
        be->sink.emit(HAL_MUSIC_EV_ERROR, HAL_MUSIC_EDECODE, be->sink.user);
    }
}

extern "C" {

hal_music_be_t* hal_music_hw_create(const hal_music_cfg_t* cfg, const hal_music_sink_t* sink, int* err)
{
    (void)cfg;
    if (!sink) {
        if (err) *err = HAL_MUSIC_EINVAL;
        return nullptr;
    }
    if (!HwPlayPathSupport::value) {
        if (err) *err = HAL_MUSIC_ENOTSUP;
        return nullptr;
    }
    hal_music_be* be = new (std::nothrow) hal_music_be();
    if (!be) {
        if (err) *err = HAL_MUSIC_EINVAL;
        return nullptr;
    }
    be->sink = *sink;
    be->stopRequested.store(false);
    be->state.store(HAL_MUSIC_ST_IDLE);
    be->player = new (std::nothrow) MediaPlayer();
    if (!be->player || !be->player->setup()) {
        delete be->player;
        delete be;
        if (err) *err = HAL_MUSIC_EDEVICE;
        return nullptr;
    }
    be->player->setStateCallback(on_media_state, be);
    return be;
}

void hal_music_hw_destroy(hal_music_be_t* be)
{
    if (!be) return;
    be->player->setStateCallback(nullptr, nullptr);
    be->player->stop();
    delete be->player;
    delete be;
}

int hal_music_hw_play(hal_music_be_t* be, const char* path, int32_t start_ms)
{
    if (!be || !path || !path[0]) return HAL_MUSIC_EINVAL;
    if (!HwPlayPathSupport::value) return HAL_MUSIC_ENOTSUP;
    int cur = be->state.load();
    if (cur == HAL_MUSIC_ST_PLAYING || cur == HAL_MUSIC_ST_PAUSED) {
        be->stopRequested.store(true);
        be->player->stop();
    }
    hw_play_path(be->player, std::string(path), HwPlayPathSupport());
    if (start_ms > 0) be->player->seek((double)start_ms);
    return HAL_MUSIC_OK;
}

int hal_music_hw_pause(hal_music_be_t* be)
{
    if (!be) return HAL_MUSIC_EINVAL;
    be->player->pause();
    return HAL_MUSIC_OK;
}

int hal_music_hw_resume(hal_music_be_t* be)
{
    if (!be) return HAL_MUSIC_EINVAL;
    be->player->resume();
    return HAL_MUSIC_OK;
}

int hal_music_hw_stop(hal_music_be_t* be)
{
    if (!be) return HAL_MUSIC_EINVAL;
    int cur = be->state.load();
    if (cur == HAL_MUSIC_ST_PLAYING || cur == HAL_MUSIC_ST_PAUSED) {
        be->stopRequested.store(true);
        be->player->stop();
    }
    return HAL_MUSIC_OK;
}

int hal_music_hw_seek(hal_music_be_t* be, int32_t position_ms)
{
    if (!be || position_ms < 0) return HAL_MUSIC_EINVAL;
    be->player->seek((double)position_ms);
    return HAL_MUSIC_OK;
}

hal_music_state_t hal_music_hw_state(const hal_music_be_t* be)
{
    if (!be) return HAL_MUSIC_ST_IDLE;
    return (hal_music_state_t)be->state.load();
}

int32_t hal_music_hw_position_ms(const hal_music_be_t* be)
{
    if (!be) return 0;
    return (int32_t)be->player->getPosition();
}

int32_t hal_music_hw_duration_ms(const hal_music_be_t* be)
{
    (void)be;
    return -1;
}

}

#else

extern "C" {

hal_music_be_t* hal_music_hw_create(const hal_music_cfg_t* cfg, const hal_music_sink_t* sink, int* err)
{
    (void)cfg; (void)sink;
    if (err) *err = HAL_MUSIC_ENOTSUP;
    return nullptr;
}

void hal_music_hw_destroy(hal_music_be_t* be) { (void)be; }
int hal_music_hw_play(hal_music_be_t* be, const char* p, int32_t s) { (void)be; (void)p; (void)s; return HAL_MUSIC_ENOTSUP; }
int hal_music_hw_pause(hal_music_be_t* be) { (void)be; return HAL_MUSIC_ENOTSUP; }
int hal_music_hw_resume(hal_music_be_t* be) { (void)be; return HAL_MUSIC_ENOTSUP; }
int hal_music_hw_stop(hal_music_be_t* be) { (void)be; return HAL_MUSIC_ENOTSUP; }
int hal_music_hw_seek(hal_music_be_t* be, int32_t p) { (void)be; (void)p; return HAL_MUSIC_ENOTSUP; }
hal_music_state_t hal_music_hw_state(const hal_music_be_t* be) { (void)be; return HAL_MUSIC_ST_IDLE; }
int32_t hal_music_hw_position_ms(const hal_music_be_t* be) { (void)be; return 0; }
int32_t hal_music_hw_duration_ms(const hal_music_be_t* be) { (void)be; return -1; }

}

#endif
