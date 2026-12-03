#ifndef HCN_MUSIC_MW_H
#define HCN_MUSIC_MW_H

#include <stdint.h>
#include <stddef.h>

#include "dev_config.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HCN_MUSIC_MW_API

#define HCN_MUSIC_MW_ABI_VERSION 1

#define HCN_MUSIC_MW_OK          0
#define HCN_MUSIC_MW_EINVAL    (-1)
#define HCN_MUSIC_MW_ENOTSUP   (-2)
#define HCN_MUSIC_MW_ESTATE    (-3)
#define HCN_MUSIC_MW_ENOENT    (-4)
#define HCN_MUSIC_MW_EIO       (-5)
#define HCN_MUSIC_MW_EDECODE   (-6)
#define HCN_MUSIC_MW_EBUSY     (-7)
#define HCN_MUSIC_MW_ENOMEM    (-8)
#define HCN_MUSIC_MW_EFULL     (-9)
#define HCN_MUSIC_MW_ECANCEL  (-10)

#define HCN_MUSIC_MW_PATH_MAX   512
#define HCN_MUSIC_MW_TAG_MAX    256
#define HCN_MUSIC_MW_LABEL_MAX   64
#define HCN_MUSIC_MW_MAX_DEVICES  4

typedef struct hcn_music hcn_music_mw_t;
typedef struct hcn_music_mw_query hcn_music_mw_query_t;
typedef struct hcn_music_mw_lyrics hcn_music_mw_lyrics_t;

typedef enum {
    HCN_MUSIC_MW_BACKEND_HW   = 0,
    HCN_MUSIC_MW_BACKEND_SW   = 1,
    HCN_MUSIC_MW_BACKEND_AUTO = 2,
    HCN_MUSIC_MW_BACKEND_NONE = 3
} hcn_music_mw_backend_t;

typedef enum {
    HCN_MUSIC_MW_ST_IDLE      = 0,
    HCN_MUSIC_MW_ST_PREPARING = 1,
    HCN_MUSIC_MW_ST_PLAYING   = 2,
    HCN_MUSIC_MW_ST_PAUSED    = 3,
    HCN_MUSIC_MW_ST_STOPPED   = 4,
    HCN_MUSIC_MW_ST_ENDED     = 5
} hcn_music_mw_state_t;

typedef enum {
    HCN_MUSIC_MW_MODE_SEQUENCE = 0,
    HCN_MUSIC_MW_MODE_LOOP_ALL = 1,
    HCN_MUSIC_MW_MODE_LOOP_ONE = 2,
    HCN_MUSIC_MW_MODE_SHUFFLE  = 3
} hcn_music_mw_mode_t;

typedef enum {
    HCN_MUSIC_MW_QUEUE_DEVICE    = 0,
    HCN_MUSIC_MW_QUEUE_FOLDER    = 1,
    HCN_MUSIC_MW_QUEUE_FAVORITES = 2,
    HCN_MUSIC_MW_QUEUE_ALBUM     = 3,
    HCN_MUSIC_MW_QUEUE_ARTIST    = 4
} hcn_music_mw_queue_kind_t;

typedef enum {
    HCN_MUSIC_MW_DEVKIND_USB   = 0,
    HCN_MUSIC_MW_DEVKIND_SD    = 1,
    HCN_MUSIC_MW_DEVKIND_FLASH = 2
} hcn_music_mw_dev_kind_t;

#define HCN_MUSIC_MW_CFG_MANUAL_POLL 0x1u

typedef enum {
    HCN_MUSIC_MW_EV_STATE = 0,
    HCN_MUSIC_MW_EV_TRACK,
    HCN_MUSIC_MW_EV_POSITION,
    HCN_MUSIC_MW_EV_TRACK_END,
    HCN_MUSIC_MW_EV_LIST_END,
    HCN_MUSIC_MW_EV_ERROR,
    HCN_MUSIC_MW_EV_PLAYLIST,
    HCN_MUSIC_MW_EV_DEVICE_ADDED,
    HCN_MUSIC_MW_EV_DEVICE_REMOVED,
    HCN_MUSIC_MW_EV_SCAN_STARTED,
    HCN_MUSIC_MW_EV_SCAN_PROGRESS,
    HCN_MUSIC_MW_EV_SCAN_DONE,
    HCN_MUSIC_MW_EV_FAVORITE,
    HCN_MUSIC_MW_EV_LIBRARY
} hcn_music_mw_event_t;

typedef void (*hcn_music_mw_event_cb_t)(hcn_music_mw_event_t ev, int32_t arg, void* user);

#define HCN_MUSIC_MW_TRK_FAVORITE  0x1u
#define HCN_MUSIC_MW_TRK_TAGGED    0x2u

typedef struct {
    uint32_t size;
    int32_t  uid;
    int32_t  device_id;
    int32_t  duration_ms;
    int32_t  track_no;
    uint32_t file_size;
    uint32_t flags;
    char     path[HCN_MUSIC_MW_PATH_MAX];
    char     folder[HCN_MUSIC_MW_PATH_MAX];
    char     title[HCN_MUSIC_MW_TAG_MAX];
    char     artist[HCN_MUSIC_MW_TAG_MAX];
    char     album[HCN_MUSIC_MW_TAG_MAX];
} hcn_music_mw_track_t;

typedef enum {
    HCN_MUSIC_MW_DEV_IDLE     = 0,
    HCN_MUSIC_MW_DEV_SCANNING = 1,
    HCN_MUSIC_MW_DEV_READY    = 2
} hcn_music_mw_dev_state_t;

typedef struct {
    uint32_t size;
    int32_t  id;
    int32_t  state;
    int32_t  kind;
    int32_t  track_count;
    char     mount_point[HCN_MUSIC_MW_PATH_MAX];
    char     label[HCN_MUSIC_MW_LABEL_MAX];
} hcn_music_mw_device_t;

typedef struct {
    uint32_t size;
    int32_t  state;
    int32_t  mode;
    int32_t  index;
    int32_t  count;
    int32_t  position_ms;
    int32_t  duration_ms;
    int32_t  backend;
    int32_t  queue_kind;
    int32_t  device_id;
    int32_t  busy;
    hcn_music_mw_track_t track;
} hcn_music_mw_status_t;

typedef struct {
    char    name[HCN_MUSIC_MW_PATH_MAX];
    int32_t track_count;
} hcn_music_mw_group_t;

typedef enum {
    HCN_MUSIC_MW_SCOPE_ALL = 0,
    HCN_MUSIC_MW_SCOPE_FAVORITES,
    HCN_MUSIC_MW_SCOPE_RECENT,
    HCN_MUSIC_MW_SCOPE_FOLDER,
    HCN_MUSIC_MW_SCOPE_ALBUM,
    HCN_MUSIC_MW_SCOPE_ARTIST,
    HCN_MUSIC_MW_SCOPE_SEARCH,
    HCN_MUSIC_MW_SCOPE_QUEUE
} hcn_music_mw_scope_t;

typedef enum {
    HCN_MUSIC_MW_GROUP_FOLDER = 0,
    HCN_MUSIC_MW_GROUP_ALBUM,
    HCN_MUSIC_MW_GROUP_ARTIST
} hcn_music_mw_group_kind_t;

#define HCN_MUSIC_MW_DEVICE_ANY  (-1)

#define HCN_MUSIC_MW_QUERY_LIGHT 0x1u

#define HCN_MUSIC_MW_SCAN_INCREMENTAL 0u
#define HCN_MUSIC_MW_SCAN_FULL        1u

typedef struct {
    uint32_t             size;
    const char*          db_path;
    const char*          audio_dev;
    hcn_music_mw_backend_t  backend;
    uint32_t             max_tracks;
    uint32_t             flags;
    hcn_music_mw_event_cb_t cb;
    void*                cb_user;
} hcn_music_mw_cfg_t;

#if MW_MUSIC_ENABLE

HCN_MUSIC_MW_API int         hcn_music_mw_abi_check(int header_version);
HCN_MUSIC_MW_API const char* hcn_music_mw_version(void);
HCN_MUSIC_MW_API uint32_t    hcn_music_mw_backends_built(void);

HCN_MUSIC_MW_API hcn_music_mw_t* hcn_music_mw_open(const hcn_music_mw_cfg_t* cfg, int* err);
HCN_MUSIC_MW_API void         hcn_music_mw_close(hcn_music_mw_t* h);
HCN_MUSIC_MW_API int          hcn_music_mw_poll(hcn_music_mw_t* h);
HCN_MUSIC_MW_API int          hcn_music_mw_suspend(hcn_music_mw_t* h);
HCN_MUSIC_MW_API int          hcn_music_mw_wake(hcn_music_mw_t* h);

HCN_MUSIC_MW_API int hcn_music_mw_device_attach(hcn_music_mw_t* h, const char* mount_point,
                                          const char* label, int32_t* device_id);
HCN_MUSIC_MW_API int hcn_music_mw_device_detach(hcn_music_mw_t* h, int32_t device_id);
HCN_MUSIC_MW_API int hcn_music_mw_device_count(hcn_music_mw_t* h);
HCN_MUSIC_MW_API int hcn_music_mw_device_get(hcn_music_mw_t* h, int index, hcn_music_mw_device_t* out);
HCN_MUSIC_MW_API int hcn_music_mw_scan(hcn_music_mw_t* h, int32_t device_id, uint32_t flags);
HCN_MUSIC_MW_API int hcn_music_mw_scan_cancel(hcn_music_mw_t* h, int32_t device_id);
HCN_MUSIC_MW_API int hcn_music_mw_device_select(hcn_music_mw_t* h, int32_t device_id);

HCN_MUSIC_MW_API int hcn_music_mw_query_open(hcn_music_mw_t* h, hcn_music_mw_scope_t scope, const char* key,
                                       int32_t device_id, uint32_t flags,
                                       hcn_music_mw_query_t** out);
HCN_MUSIC_MW_API int hcn_music_mw_query_count(const hcn_music_mw_query_t* q);
HCN_MUSIC_MW_API int hcn_music_mw_query_get(hcn_music_mw_query_t* q, int index, hcn_music_mw_track_t* out);
HCN_MUSIC_MW_API int hcn_music_mw_query_range(hcn_music_mw_query_t* q, int first, int n,
                                        hcn_music_mw_track_t* out);
HCN_MUSIC_MW_API void hcn_music_mw_query_close(hcn_music_mw_query_t* q);

HCN_MUSIC_MW_API int hcn_music_mw_group_count(hcn_music_mw_t* h, hcn_music_mw_group_kind_t kind,
                                        int32_t device_id);
HCN_MUSIC_MW_API int hcn_music_mw_group_range(hcn_music_mw_t* h, hcn_music_mw_group_kind_t kind,
                                        int32_t device_id, int first, int n,
                                        hcn_music_mw_group_t* out);

HCN_MUSIC_MW_API int hcn_music_mw_set_queue(hcn_music_mw_t* h, const hcn_music_mw_query_t* q);
HCN_MUSIC_MW_API int hcn_music_mw_queue_restore(hcn_music_mw_t* h);
HCN_MUSIC_MW_API int hcn_music_mw_play_query(hcn_music_mw_t* h, const hcn_music_mw_query_t* q, int index);
HCN_MUSIC_MW_API int hcn_music_mw_play(hcn_music_mw_t* h, int index);
HCN_MUSIC_MW_API int hcn_music_mw_pause(hcn_music_mw_t* h);
HCN_MUSIC_MW_API int hcn_music_mw_resume(hcn_music_mw_t* h);
HCN_MUSIC_MW_API int hcn_music_mw_toggle(hcn_music_mw_t* h);
HCN_MUSIC_MW_API int hcn_music_mw_stop(hcn_music_mw_t* h);
HCN_MUSIC_MW_API int hcn_music_mw_next(hcn_music_mw_t* h);
HCN_MUSIC_MW_API int hcn_music_mw_prev(hcn_music_mw_t* h);
HCN_MUSIC_MW_API int hcn_music_mw_seek(hcn_music_mw_t* h, int32_t position_ms);
HCN_MUSIC_MW_API int hcn_music_mw_seek_by(hcn_music_mw_t* h, int32_t delta_ms);
HCN_MUSIC_MW_API int hcn_music_mw_set_mode(hcn_music_mw_t* h, hcn_music_mw_mode_t mode);
HCN_MUSIC_MW_API int hcn_music_mw_get_status(hcn_music_mw_t* h, hcn_music_mw_status_t* out);
HCN_MUSIC_MW_API int hcn_music_mw_restore_last(hcn_music_mw_t* h, int autoplay);

HCN_MUSIC_MW_API int hcn_music_mw_favorite_set(hcn_music_mw_t* h, const char* path, int on);
HCN_MUSIC_MW_API int hcn_music_mw_favorite_get(hcn_music_mw_t* h, const char* path);
HCN_MUSIC_MW_API int hcn_music_mw_toggle_favorite(hcn_music_mw_t* h);

HCN_MUSIC_MW_API int  hcn_music_mw_read_tags(const char* path, hcn_music_mw_track_t* out);
HCN_MUSIC_MW_API int  hcn_music_mw_get_art(const char* path, uint8_t** data, size_t* size,
                                     const char** mime);
HCN_MUSIC_MW_API int  hcn_music_mw_extract_art(const char* path, uint8_t** data, size_t* size,
                                         const char** mime);
HCN_MUSIC_MW_API void hcn_music_mw_free(void* p);

HCN_MUSIC_MW_API int  hcn_music_mw_image_info(const uint8_t* data, size_t size, int* w, int* h);
HCN_MUSIC_MW_API int  hcn_music_mw_image_decode(const uint8_t* data, size_t size, uint8_t** rgba, int* w, int* h);

HCN_MUSIC_MW_API hcn_music_mw_lyrics_t* hcn_music_mw_lyrics_open(const char* track_path);
HCN_MUSIC_MW_API int  hcn_music_mw_lyrics_count(const hcn_music_mw_lyrics_t* l);
HCN_MUSIC_MW_API int  hcn_music_mw_lyrics_line(const hcn_music_mw_lyrics_t* l, int index,
                                         int32_t* time_ms, const char** text);
HCN_MUSIC_MW_API int  hcn_music_mw_lyrics_find(const hcn_music_mw_lyrics_t* l, int32_t time_ms);
HCN_MUSIC_MW_API void hcn_music_mw_lyrics_close(hcn_music_mw_lyrics_t* l);

HCN_MUSIC_MW_API int hcn_music_mw_init(void);
HCN_MUSIC_MW_API void hcn_music_mw_deinit(void);

#else

static inline int hcn_music_mw_abi_check(int header_version) { (void)header_version; return HCN_MUSIC_MW_ENOTSUP; }
static inline const char* hcn_music_mw_version(void) { return NULL; }
static inline uint32_t hcn_music_mw_backends_built(void) { return 0; }
static inline hcn_music_mw_t* hcn_music_mw_open(const hcn_music_mw_cfg_t* cfg, int* err) { (void)cfg; (void)err; return NULL; }
static inline void hcn_music_mw_close(hcn_music_mw_t* h) { (void)h; }
static inline int hcn_music_mw_poll(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_suspend(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_wake(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_device_attach(hcn_music_mw_t* h, const char* mount_point, const char* label, int32_t* device_id) { (void)h; (void)mount_point; (void)label; (void)device_id; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_device_detach(hcn_music_mw_t* h, int32_t device_id) { (void)h; (void)device_id; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_device_count(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_device_get(hcn_music_mw_t* h, int index, hcn_music_mw_device_t* out) { (void)h; (void)index; (void)out; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_scan(hcn_music_mw_t* h, int32_t device_id, uint32_t flags) { (void)h; (void)device_id; (void)flags; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_scan_cancel(hcn_music_mw_t* h, int32_t device_id) { (void)h; (void)device_id; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_device_select(hcn_music_mw_t* h, int32_t device_id) { (void)h; (void)device_id; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_query_open(hcn_music_mw_t* h, hcn_music_mw_scope_t scope, const char* key, int32_t device_id, uint32_t flags, hcn_music_mw_query_t** out) { (void)h; (void)scope; (void)key; (void)device_id; (void)flags; (void)out; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_query_count(const hcn_music_mw_query_t* q) { (void)q; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_query_get(hcn_music_mw_query_t* q, int index, hcn_music_mw_track_t* out) { (void)q; (void)index; (void)out; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_query_range(hcn_music_mw_query_t* q, int first, int n, hcn_music_mw_track_t* out) { (void)q; (void)first; (void)n; (void)out; return HCN_MUSIC_MW_ENOTSUP; }
static inline void hcn_music_mw_query_close(hcn_music_mw_query_t* q) { (void)q; }
static inline int hcn_music_mw_group_count(hcn_music_mw_t* h, hcn_music_mw_group_kind_t kind, int32_t device_id) { (void)h; (void)kind; (void)device_id; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_group_range(hcn_music_mw_t* h, hcn_music_mw_group_kind_t kind, int32_t device_id, int first, int n, hcn_music_mw_group_t* out) { (void)h; (void)kind; (void)device_id; (void)first; (void)n; (void)out; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_set_queue(hcn_music_mw_t* h, const hcn_music_mw_query_t* q) { (void)h; (void)q; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_queue_restore(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_play_query(hcn_music_mw_t* h, const hcn_music_mw_query_t* q, int index) { (void)h; (void)q; (void)index; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_play(hcn_music_mw_t* h, int index) { (void)h; (void)index; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_pause(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_resume(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_toggle(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_stop(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_next(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_prev(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_seek(hcn_music_mw_t* h, int32_t position_ms) { (void)h; (void)position_ms; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_seek_by(hcn_music_mw_t* h, int32_t delta_ms) { (void)h; (void)delta_ms; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_set_mode(hcn_music_mw_t* h, hcn_music_mw_mode_t mode) { (void)h; (void)mode; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_get_status(hcn_music_mw_t* h, hcn_music_mw_status_t* out) { (void)h; (void)out; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_restore_last(hcn_music_mw_t* h, int autoplay) { (void)h; (void)autoplay; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_favorite_set(hcn_music_mw_t* h, const char* path, int on) { (void)h; (void)path; (void)on; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_favorite_get(hcn_music_mw_t* h, const char* path) { (void)h; (void)path; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_toggle_favorite(hcn_music_mw_t* h) { (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_read_tags(const char* path, hcn_music_mw_track_t* out) { (void)path; (void)out; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_get_art(const char* path, uint8_t** data, size_t* size, const char** mime) { (void)path; (void)data; (void)size; (void)mime; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_extract_art(const char* path, uint8_t** data, size_t* size, const char** mime) { (void)path; (void)data; (void)size; (void)mime; return HCN_MUSIC_MW_ENOTSUP; }
static inline void hcn_music_mw_free(void* p) { (void)p; }
static inline int hcn_music_mw_image_info(const uint8_t* data, size_t size, int* w, int* h) { (void)data; (void)size; (void)w; (void)h; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_image_decode(const uint8_t* data, size_t size, uint8_t** rgba, int* w, int* h) { (void)data; (void)size; (void)w; (void)h; if (rgba) *rgba = NULL; return HCN_MUSIC_MW_ENOTSUP; }
static inline hcn_music_mw_lyrics_t* hcn_music_mw_lyrics_open(const char* track_path) { (void)track_path; return NULL; }
static inline int hcn_music_mw_lyrics_count(const hcn_music_mw_lyrics_t* l) { (void)l; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_lyrics_line(const hcn_music_mw_lyrics_t* l, int index, int32_t* time_ms, const char** text) { (void)l; (void)index; (void)time_ms; (void)text; return HCN_MUSIC_MW_ENOTSUP; }
static inline int hcn_music_mw_lyrics_find(const hcn_music_mw_lyrics_t* l, int32_t time_ms) { (void)l; (void)time_ms; return HCN_MUSIC_MW_ENOTSUP; }
static inline void hcn_music_mw_lyrics_close(hcn_music_mw_lyrics_t* l) { (void)l; }
static inline int hcn_music_mw_init(void) { return -1; }
static inline void hcn_music_mw_deinit(void) {}

#endif

#ifdef __cplusplus
}
#endif

#endif
