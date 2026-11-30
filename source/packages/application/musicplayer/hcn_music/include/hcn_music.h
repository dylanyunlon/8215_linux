#ifndef HCN_MUSIC_H
#define HCN_MUSIC_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__)
#define HCN_MUSIC_API __attribute__((visibility("default")))
#else
#define HCN_MUSIC_API
#endif

#define HCN_MUSIC_ABI_VERSION 1

#define HCN_MUSIC_OK          0
#define HCN_MUSIC_EINVAL    (-1)
#define HCN_MUSIC_ENOTSUP   (-2)
#define HCN_MUSIC_ESTATE    (-3)
#define HCN_MUSIC_ENOENT    (-4)
#define HCN_MUSIC_EIO       (-5)
#define HCN_MUSIC_EDECODE   (-6)
#define HCN_MUSIC_EBUSY     (-7)
#define HCN_MUSIC_ENOMEM    (-8)
#define HCN_MUSIC_EFULL     (-9)
#define HCN_MUSIC_ECANCEL  (-10)

#define HCN_MUSIC_PATH_MAX   512
#define HCN_MUSIC_TAG_MAX    256
#define HCN_MUSIC_LABEL_MAX   64
#define HCN_MUSIC_MAX_DEVICES  4

typedef struct hcn_music hcn_music_t;
typedef struct hcn_music_query hcn_music_query_t;
typedef struct hcn_music_lyrics hcn_music_lyrics_t;

typedef enum {
    HCN_MUSIC_BACKEND_HW   = 0,
    HCN_MUSIC_BACKEND_SW   = 1,
    HCN_MUSIC_BACKEND_AUTO = 2,
    HCN_MUSIC_BACKEND_NONE = 3
} hcn_music_backend_t;

typedef enum {
    HCN_MUSIC_ST_IDLE      = 0,
    HCN_MUSIC_ST_PREPARING = 1,
    HCN_MUSIC_ST_PLAYING   = 2,
    HCN_MUSIC_ST_PAUSED    = 3,
    HCN_MUSIC_ST_STOPPED   = 4,
    HCN_MUSIC_ST_ENDED     = 5
} hcn_music_state_t;

typedef enum {
    HCN_MUSIC_MODE_SEQUENCE = 0,
    HCN_MUSIC_MODE_LOOP_ALL = 1,
    HCN_MUSIC_MODE_LOOP_ONE = 2,
    HCN_MUSIC_MODE_SHUFFLE  = 3
} hcn_music_mode_t;

typedef enum {
    HCN_MUSIC_QUEUE_DEVICE    = 0,
    HCN_MUSIC_QUEUE_FOLDER    = 1,
    HCN_MUSIC_QUEUE_FAVORITES = 2,
    HCN_MUSIC_QUEUE_ALBUM     = 3,
    HCN_MUSIC_QUEUE_ARTIST    = 4
} hcn_music_queue_kind_t;

typedef enum {
    HCN_MUSIC_DEVKIND_USB   = 0,
    HCN_MUSIC_DEVKIND_SD    = 1,
    HCN_MUSIC_DEVKIND_FLASH = 2
} hcn_music_dev_kind_t;

#define HCN_MUSIC_CFG_MANUAL_POLL 0x1u

typedef enum {
    HCN_MUSIC_EV_STATE = 0,
    HCN_MUSIC_EV_TRACK,
    HCN_MUSIC_EV_POSITION,
    HCN_MUSIC_EV_TRACK_END,
    HCN_MUSIC_EV_LIST_END,
    HCN_MUSIC_EV_ERROR,
    HCN_MUSIC_EV_PLAYLIST,
    HCN_MUSIC_EV_DEVICE_ADDED,
    HCN_MUSIC_EV_DEVICE_REMOVED,
    HCN_MUSIC_EV_SCAN_STARTED,
    HCN_MUSIC_EV_SCAN_PROGRESS,
    HCN_MUSIC_EV_SCAN_DONE,
    HCN_MUSIC_EV_FAVORITE,
    HCN_MUSIC_EV_LIBRARY
} hcn_music_event_t;

typedef void (*hcn_music_event_cb_t)(hcn_music_event_t ev, int32_t arg, void* user);

#define HCN_MUSIC_TRK_FAVORITE  0x1u
#define HCN_MUSIC_TRK_TAGGED    0x2u

typedef struct {
    uint32_t size;
    int32_t  uid;
    int32_t  device_id;
    int32_t  duration_ms;
    int32_t  track_no;
    uint32_t file_size;
    uint32_t flags;
    char     path[HCN_MUSIC_PATH_MAX];
    char     folder[HCN_MUSIC_PATH_MAX];
    char     title[HCN_MUSIC_TAG_MAX];
    char     artist[HCN_MUSIC_TAG_MAX];
    char     album[HCN_MUSIC_TAG_MAX];
} hcn_music_track_t;

typedef enum {
    HCN_MUSIC_DEV_IDLE     = 0,
    HCN_MUSIC_DEV_SCANNING = 1,
    HCN_MUSIC_DEV_READY    = 2
} hcn_music_dev_state_t;

typedef struct {
    uint32_t size;
    int32_t  id;
    int32_t  state;
    int32_t  kind;
    int32_t  track_count;
    char     mount_point[HCN_MUSIC_PATH_MAX];
    char     label[HCN_MUSIC_LABEL_MAX];
} hcn_music_device_t;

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
    hcn_music_track_t track;
} hcn_music_status_t;

typedef struct {
    char    name[HCN_MUSIC_PATH_MAX];
    int32_t track_count;
} hcn_music_group_t;

typedef enum {
    HCN_MUSIC_SCOPE_ALL = 0,
    HCN_MUSIC_SCOPE_FAVORITES,
    HCN_MUSIC_SCOPE_RECENT,
    HCN_MUSIC_SCOPE_FOLDER,
    HCN_MUSIC_SCOPE_ALBUM,
    HCN_MUSIC_SCOPE_ARTIST,
    HCN_MUSIC_SCOPE_SEARCH,
    HCN_MUSIC_SCOPE_QUEUE
} hcn_music_scope_t;

typedef enum {
    HCN_MUSIC_GROUP_FOLDER = 0,
    HCN_MUSIC_GROUP_ALBUM,
    HCN_MUSIC_GROUP_ARTIST
} hcn_music_group_kind_t;

#define HCN_MUSIC_DEVICE_ANY  (-1)

#define HCN_MUSIC_QUERY_LIGHT 0x1u

#define HCN_MUSIC_SCAN_INCREMENTAL 0u
#define HCN_MUSIC_SCAN_FULL        1u

typedef struct {
    uint32_t             size;
    const char*          db_path;
    const char*          audio_dev;
    hcn_music_backend_t  backend;
    uint32_t             max_tracks;
    uint32_t             flags;
    hcn_music_event_cb_t cb;
    void*                cb_user;
} hcn_music_cfg_t;

HCN_MUSIC_API int         hcn_music_abi_check(int header_version);
HCN_MUSIC_API const char* hcn_music_version(void);
HCN_MUSIC_API uint32_t    hcn_music_backends_built(void);

HCN_MUSIC_API hcn_music_t* hcn_music_open(const hcn_music_cfg_t* cfg, int* err);
HCN_MUSIC_API void         hcn_music_close(hcn_music_t* h);
HCN_MUSIC_API int          hcn_music_poll(hcn_music_t* h);
HCN_MUSIC_API int          hcn_music_suspend(hcn_music_t* h);
HCN_MUSIC_API int          hcn_music_wake(hcn_music_t* h);

HCN_MUSIC_API int hcn_music_device_attach(hcn_music_t* h, const char* mount_point,
                                          const char* label, int32_t* device_id);
HCN_MUSIC_API int hcn_music_device_detach(hcn_music_t* h, int32_t device_id);
HCN_MUSIC_API int hcn_music_device_count(hcn_music_t* h);
HCN_MUSIC_API int hcn_music_device_get(hcn_music_t* h, int index, hcn_music_device_t* out);
HCN_MUSIC_API int hcn_music_scan(hcn_music_t* h, int32_t device_id, uint32_t flags);
HCN_MUSIC_API int hcn_music_scan_cancel(hcn_music_t* h, int32_t device_id);
HCN_MUSIC_API int hcn_music_device_select(hcn_music_t* h, int32_t device_id);

HCN_MUSIC_API int hcn_music_query_open(hcn_music_t* h, hcn_music_scope_t scope, const char* key,
                                       int32_t device_id, uint32_t flags,
                                       hcn_music_query_t** out);
HCN_MUSIC_API int hcn_music_query_count(const hcn_music_query_t* q);
HCN_MUSIC_API int hcn_music_query_get(hcn_music_query_t* q, int index, hcn_music_track_t* out);
HCN_MUSIC_API int hcn_music_query_range(hcn_music_query_t* q, int first, int n,
                                        hcn_music_track_t* out);
HCN_MUSIC_API void hcn_music_query_close(hcn_music_query_t* q);

HCN_MUSIC_API int hcn_music_group_count(hcn_music_t* h, hcn_music_group_kind_t kind,
                                        int32_t device_id);
HCN_MUSIC_API int hcn_music_group_range(hcn_music_t* h, hcn_music_group_kind_t kind,
                                        int32_t device_id, int first, int n,
                                        hcn_music_group_t* out);

HCN_MUSIC_API int hcn_music_set_queue(hcn_music_t* h, const hcn_music_query_t* q);
HCN_MUSIC_API int hcn_music_queue_restore(hcn_music_t* h);
HCN_MUSIC_API int hcn_music_play_query(hcn_music_t* h, const hcn_music_query_t* q, int index);
HCN_MUSIC_API int hcn_music_play(hcn_music_t* h, int index);
HCN_MUSIC_API int hcn_music_pause(hcn_music_t* h);
HCN_MUSIC_API int hcn_music_resume(hcn_music_t* h);
HCN_MUSIC_API int hcn_music_toggle(hcn_music_t* h);
HCN_MUSIC_API int hcn_music_stop(hcn_music_t* h);
HCN_MUSIC_API int hcn_music_next(hcn_music_t* h);
HCN_MUSIC_API int hcn_music_prev(hcn_music_t* h);
HCN_MUSIC_API int hcn_music_seek(hcn_music_t* h, int32_t position_ms);
HCN_MUSIC_API int hcn_music_seek_by(hcn_music_t* h, int32_t delta_ms);
HCN_MUSIC_API int hcn_music_set_mode(hcn_music_t* h, hcn_music_mode_t mode);
HCN_MUSIC_API int hcn_music_get_status(hcn_music_t* h, hcn_music_status_t* out);
HCN_MUSIC_API int hcn_music_restore_last(hcn_music_t* h, int autoplay);

HCN_MUSIC_API int hcn_music_favorite_set(hcn_music_t* h, const char* path, int on);
HCN_MUSIC_API int hcn_music_favorite_get(hcn_music_t* h, const char* path);
HCN_MUSIC_API int hcn_music_toggle_favorite(hcn_music_t* h);

HCN_MUSIC_API int  hcn_music_read_tags(const char* path, hcn_music_track_t* out);
HCN_MUSIC_API int  hcn_music_get_art(const char* path, uint8_t** data, size_t* size,
                                     const char** mime);
HCN_MUSIC_API int  hcn_music_extract_art(const char* path, uint8_t** data, size_t* size,
                                         const char** mime);
HCN_MUSIC_API void hcn_music_free(void* p);

HCN_MUSIC_API hcn_music_lyrics_t* hcn_music_lyrics_open(const char* track_path);
HCN_MUSIC_API int  hcn_music_lyrics_count(const hcn_music_lyrics_t* l);
HCN_MUSIC_API int  hcn_music_lyrics_line(const hcn_music_lyrics_t* l, int index,
                                         int32_t* time_ms, const char** text);
HCN_MUSIC_API int  hcn_music_lyrics_find(const hcn_music_lyrics_t* l, int32_t time_ms);
HCN_MUSIC_API void hcn_music_lyrics_close(hcn_music_lyrics_t* l);

#ifdef __cplusplus
}
#endif

#endif
