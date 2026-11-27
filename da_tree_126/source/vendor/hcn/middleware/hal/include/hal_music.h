#ifndef __HAL_MUSIC_H__
#define __HAL_MUSIC_H__

#include <stdint.h>
#include <stddef.h>

#ifndef HAL_MUSIC_HW
#define HAL_MUSIC_HW 1
#endif

#if defined(__GNUC__)
#define HAL_MUSIC_API __attribute__((visibility("default")))
#else
#define HAL_MUSIC_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define HAL_MUSIC_ABI_VERSION 1

#define HAL_MUSIC_OK        0
#define HAL_MUSIC_EINVAL   (-1)
#define HAL_MUSIC_ENOTSUP  (-2)
#define HAL_MUSIC_EOPEN    (-3)
#define HAL_MUSIC_EDECODE  (-4)
#define HAL_MUSIC_EDEVICE  (-5)
#define HAL_MUSIC_ESTATE   (-6)

typedef enum {
    HAL_MUSIC_BACKEND_HW   = 0,
    HAL_MUSIC_BACKEND_SW   = 1,
    HAL_MUSIC_BACKEND_AUTO = 2,
    HAL_MUSIC_BACKEND_NONE = 3,
} hal_music_backend_t;

typedef enum {
    HAL_MUSIC_ST_IDLE    = 0,
    HAL_MUSIC_ST_PLAYING = 1,
    HAL_MUSIC_ST_PAUSED  = 2,
    HAL_MUSIC_ST_STOPPED = 3,
} hal_music_state_t;

typedef enum {
    HAL_MUSIC_EV_STATE    = 0,
    HAL_MUSIC_EV_FINISHED = 1,
    HAL_MUSIC_EV_ERROR    = 2,
    HAL_MUSIC_EV_POSITION = 3,
} hal_music_event_t;

typedef void (*hal_music_event_cb_t)(hal_music_event_t ev, int32_t arg, void* user);

typedef struct hal_music hal_music_t;

typedef struct {
    uint32_t             size;
    hal_music_backend_t  backend;
    const char*          audio_dev;
    hal_music_event_cb_t cb;
    void*                cb_user;
} hal_music_cfg_t;

HAL_MUSIC_API int  hal_music_abi_check(int header_version);

HAL_MUSIC_API hal_music_t* hal_music_open(const hal_music_cfg_t* cfg, int* err);

HAL_MUSIC_API void hal_music_close(hal_music_t* h);

HAL_MUSIC_API int  hal_music_play(hal_music_t* h, const char* path, int32_t start_ms);
HAL_MUSIC_API int  hal_music_play_on(hal_music_t* h, hal_music_backend_t backend, const char* path, int32_t start_ms);
HAL_MUSIC_API int  hal_music_pause(hal_music_t* h);
HAL_MUSIC_API int  hal_music_resume(hal_music_t* h);
HAL_MUSIC_API int  hal_music_stop(hal_music_t* h);
HAL_MUSIC_API int  hal_music_seek(hal_music_t* h, int32_t position_ms);

HAL_MUSIC_API hal_music_state_t hal_music_state(const hal_music_t* h);
HAL_MUSIC_API int32_t hal_music_position_ms(const hal_music_t* h);
HAL_MUSIC_API int32_t hal_music_duration_ms(const hal_music_t* h);
HAL_MUSIC_API hal_music_backend_t hal_music_backend(const hal_music_t* h);

HAL_MUSIC_API uint32_t hal_music_backends_built(void);

HAL_MUSIC_API const char* hal_music_backend_name(const hal_music_t* h);

#ifdef __cplusplus
}
#endif
#endif
