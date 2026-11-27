#ifndef __HAL_MUSIC_PRIV_H__
#define __HAL_MUSIC_PRIV_H__

#include "hal_music.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hal_music_be hal_music_be_t;

typedef struct {
    void (*emit)(hal_music_event_t ev, int32_t arg, void* user);
    void* user;
} hal_music_sink_t;

hal_music_be_t* hal_music_sw_create(const hal_music_cfg_t* cfg, const hal_music_sink_t* sink, int* err);
void hal_music_sw_destroy(hal_music_be_t* be);
int hal_music_sw_play(hal_music_be_t* be, const char* path, int32_t start_ms);
int hal_music_sw_pause(hal_music_be_t* be);
int hal_music_sw_resume(hal_music_be_t* be);
int hal_music_sw_stop(hal_music_be_t* be);
int hal_music_sw_seek(hal_music_be_t* be, int32_t position_ms);
hal_music_state_t hal_music_sw_state(const hal_music_be_t* be);
int32_t hal_music_sw_position_ms(const hal_music_be_t* be);
int32_t hal_music_sw_duration_ms(const hal_music_be_t* be);

hal_music_be_t* hal_music_hw_create(const hal_music_cfg_t* cfg, const hal_music_sink_t* sink, int* err);
void hal_music_hw_destroy(hal_music_be_t* be);
int hal_music_hw_play(hal_music_be_t* be, const char* path, int32_t start_ms);
int hal_music_hw_pause(hal_music_be_t* be);
int hal_music_hw_resume(hal_music_be_t* be);
int hal_music_hw_stop(hal_music_be_t* be);
int hal_music_hw_seek(hal_music_be_t* be, int32_t position_ms);
hal_music_state_t hal_music_hw_state(const hal_music_be_t* be);
int32_t hal_music_hw_position_ms(const hal_music_be_t* be);
int32_t hal_music_hw_duration_ms(const hal_music_be_t* be);

#ifdef __cplusplus
}
#endif
#endif
