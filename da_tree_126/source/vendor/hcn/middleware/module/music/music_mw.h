#ifndef __MUSIC_MW_H__
#define __MUSIC_MW_H__

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include "dev_config.h"
#include "hal_music.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef MW_MUSIC_MAX_PATH
#define MW_MUSIC_MAX_PATH      512
#endif
#ifndef MW_MUSIC_LIST_INIT_CAP
#define MW_MUSIC_LIST_INIT_CAP 512
#endif
#ifndef MW_MUSIC_RETRY_SW
#define MW_MUSIC_RETRY_SW      1
#endif

typedef enum {
    MUSIC_MODE_SEQUENTIAL = 0,
    MUSIC_MODE_REPEAT_ALL = 1,
    MUSIC_MODE_REPEAT_ONE = 2,
    MUSIC_MODE_SHUFFLE    = 3,
} music_mode_t;

typedef enum {
    MUSIC_EV_STATE      = 0,
    MUSIC_EV_TRACK      = 1,
    MUSIC_EV_POSITION   = 2,
    MUSIC_EV_LIST_END   = 3,
    MUSIC_EV_ERROR      = 4,
    MUSIC_EV_MEDIA      = 5,
    MUSIC_EV_SCAN       = 6,
} music_event_t;

typedef struct {
    int32_t  index;
    int32_t  duration_ms;
    int32_t  backend;
    uint8_t  scan_done;
    char     mount[128];
} music_info_t;

typedef struct {
    int (*start)(const char* mount_point, void* user);
    int (*cancel)(void* user);
    void* user;
} music_scan_ops_t;

typedef void (*music_event_cb_t)(music_event_t ev, int32_t arg,
                                 const music_info_t* info, void* user);

typedef struct {
    int32_t uid;
    char    path[MW_MUSIC_MAX_PATH];
} music_track_t;

#if MW_MUSIC_ENABLE

int  music_mw_init(void);
void music_mw_deinit(void);

void music_mw_set_callback(music_event_cb_t cb, void* user);

int  music_mw_set_playlist(const music_track_t* tracks, int count);
int  music_mw_playlist_count(void);

int  music_mw_get_track(int index, char* out, size_t cap);

int  music_mw_play(int index);
int  music_mw_pause(void);
int  music_mw_resume(void);
int  music_mw_stop(void);
int  music_mw_next(void);
int  music_mw_prev(void);
int  music_mw_seek(int position_ms);

void music_mw_set_mode(music_mode_t mode);
music_mode_t music_mw_get_mode(void);

hal_music_state_t music_mw_state(void);
int  music_mw_current_index(void);
int  music_mw_position_ms(void);
int  music_mw_duration_ms(void);
hal_music_backend_t music_mw_backend(void);

void music_mw_set_scan_ops(const music_scan_ops_t* ops);
int  music_mw_scan_start(const char* mount_point);
int  music_mw_scan_cancel(void);

#else

static inline int  music_mw_init(void) { return HAL_MUSIC_ENOTSUP; }
static inline void music_mw_deinit(void) {}
static inline void music_mw_set_callback(music_event_cb_t cb, void* u) { (void)cb; (void)u; }
static inline int  music_mw_set_playlist(const music_track_t* t, int n) { (void)t; (void)n; return HAL_MUSIC_ENOTSUP; }
static inline int  music_mw_playlist_count(void) { return 0; }
static inline int  music_mw_get_track(int i, char* o, size_t c) { (void)i; (void)o; (void)c; return HAL_MUSIC_ENOTSUP; }
static inline int  music_mw_play(int i) { (void)i; return HAL_MUSIC_ENOTSUP; }
static inline int  music_mw_pause(void) { return HAL_MUSIC_ENOTSUP; }
static inline int  music_mw_resume(void) { return HAL_MUSIC_ENOTSUP; }
static inline int  music_mw_stop(void) { return HAL_MUSIC_ENOTSUP; }
static inline int  music_mw_next(void) { return HAL_MUSIC_ENOTSUP; }
static inline int  music_mw_prev(void) { return HAL_MUSIC_ENOTSUP; }
static inline int  music_mw_seek(int p) { (void)p; return HAL_MUSIC_ENOTSUP; }
static inline void music_mw_set_mode(music_mode_t m) { (void)m; }
static inline music_mode_t music_mw_get_mode(void) { return MUSIC_MODE_SEQUENTIAL; }
static inline hal_music_state_t music_mw_state(void) { return HAL_MUSIC_ST_IDLE; }
static inline int  music_mw_current_index(void) { return -1; }
static inline int  music_mw_position_ms(void) { return 0; }
static inline int  music_mw_duration_ms(void) { return -1; }
static inline hal_music_backend_t music_mw_backend(void) { return HAL_MUSIC_BACKEND_NONE; }
static inline void music_mw_set_scan_ops(const music_scan_ops_t* o) { (void)o; }
static inline int  music_mw_scan_start(const char* m) { (void)m; return HAL_MUSIC_ENOTSUP; }
static inline int  music_mw_scan_cancel(void) { return HAL_MUSIC_ENOTSUP; }

#endif

#ifdef __cplusplus
}
#endif
#endif
