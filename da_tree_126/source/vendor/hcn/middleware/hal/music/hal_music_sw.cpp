#include "hal_music_priv.h"
#include "soft_player.h"

#include <new>

struct hal_music_be {
    SoftPlayerContext* sp;
    hal_music_sink_t sink;
};

static void on_soft_state(SoftPlayerState st, void* user)
{
    hal_music_be* be = static_cast<hal_music_be*>(user);
    if (!be || !be->sink.emit) return;
    switch (st) {
    case SOFT_STATE_PLAYING:
        be->sink.emit(HAL_MUSIC_EV_STATE, HAL_MUSIC_ST_PLAYING, be->sink.user);
        break;
    case SOFT_STATE_PAUSED:
        be->sink.emit(HAL_MUSIC_EV_STATE, HAL_MUSIC_ST_PAUSED, be->sink.user);
        break;
    case SOFT_STATE_STOPPED:
        be->sink.emit(HAL_MUSIC_EV_STATE, HAL_MUSIC_ST_STOPPED, be->sink.user);
        be->sink.emit(HAL_MUSIC_EV_FINISHED, 0, be->sink.user);
        break;
    case SOFT_STATE_ERROR:
        be->sink.emit(HAL_MUSIC_EV_ERROR, HAL_MUSIC_EDECODE, be->sink.user);
        break;
    default:
        break;
    }
}

extern "C" {

hal_music_be_t* hal_music_sw_create(const hal_music_cfg_t* cfg, const hal_music_sink_t* sink, int* err)
{
    (void)cfg;
    if (!sink) {
        if (err) *err = HAL_MUSIC_EINVAL;
        return nullptr;
    }
    hal_music_be* be = new (std::nothrow) hal_music_be();
    if (!be) {
        if (err) *err = HAL_MUSIC_EINVAL;
        return nullptr;
    }
    be->sink = *sink;
    be->sp = soft_player_create();
    if (!be->sp) {
        delete be;
        if (err) *err = HAL_MUSIC_EDEVICE;
        return nullptr;
    }
    soft_player_set_state_callback(be->sp, on_soft_state, be);
    return be;
}

void hal_music_sw_destroy(hal_music_be_t* be)
{
    if (!be) return;
    soft_player_stop(be->sp);
    soft_player_set_state_callback(be->sp, nullptr, nullptr);
    soft_player_destroy(be->sp);
    delete be;
}

int hal_music_sw_play(hal_music_be_t* be, const char* path, int32_t start_ms)
{
    if (!be || !path || !path[0]) return HAL_MUSIC_EINVAL;
    if (soft_player_play(be->sp, path) != 0) return HAL_MUSIC_EOPEN;
    if (start_ms > 0) soft_player_seek(be->sp, (double)start_ms / 1000.0);
    return HAL_MUSIC_OK;
}

int hal_music_sw_pause(hal_music_be_t* be)
{
    if (!be) return HAL_MUSIC_EINVAL;
    if (soft_player_get_state(be->sp) != SOFT_STATE_PLAYING) return HAL_MUSIC_ESTATE;
    return soft_player_pause(be->sp) == 0 ? HAL_MUSIC_OK : HAL_MUSIC_ESTATE;
}

int hal_music_sw_resume(hal_music_be_t* be)
{
    if (!be) return HAL_MUSIC_EINVAL;
    if (soft_player_get_state(be->sp) != SOFT_STATE_PAUSED) return HAL_MUSIC_ESTATE;
    return soft_player_resume(be->sp) == 0 ? HAL_MUSIC_OK : HAL_MUSIC_ESTATE;
}

int hal_music_sw_stop(hal_music_be_t* be)
{
    if (!be) return HAL_MUSIC_EINVAL;
    return soft_player_stop(be->sp) == 0 ? HAL_MUSIC_OK : HAL_MUSIC_ESTATE;
}

int hal_music_sw_seek(hal_music_be_t* be, int32_t position_ms)
{
    if (!be || position_ms < 0) return HAL_MUSIC_EINVAL;
    return soft_player_seek(be->sp, (double)position_ms / 1000.0) == 0 ? HAL_MUSIC_OK : HAL_MUSIC_ESTATE;
}

hal_music_state_t hal_music_sw_state(const hal_music_be_t* be)
{
    if (!be) return HAL_MUSIC_ST_IDLE;
    switch (soft_player_get_state(be->sp)) {
    case SOFT_STATE_PLAYING: return HAL_MUSIC_ST_PLAYING;
    case SOFT_STATE_PAUSED:  return HAL_MUSIC_ST_PAUSED;
    case SOFT_STATE_STOPPED: return HAL_MUSIC_ST_STOPPED;
    default:                 return HAL_MUSIC_ST_IDLE;
    }
}

int32_t hal_music_sw_position_ms(const hal_music_be_t* be)
{
    if (!be) return 0;
    return (int32_t)(soft_player_get_position(be->sp) * 1000.0);
}

int32_t hal_music_sw_duration_ms(const hal_music_be_t* be)
{
    if (!be) return -1;
    double d = soft_player_get_duration(be->sp);
    return d > 0.0 ? (int32_t)(d * 1000.0) : -1;
}

}
