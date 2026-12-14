#ifndef __MEDIA_MUSIC_ENGINE_TYPES_H__
#define __MEDIA_MUSIC_ENGINE_TYPES_H__

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MUSIC_INIT_CAPACITY   512
#define MUSIC_MAX_FILES       65536
#define MUSIC_MAX_PATH_LEN    512
#define MUSIC_MAX_TAG_LEN     256
#define MUSIC_DB_PATH         "/data/music/music.db"
#define MUSIC_DB_DIR          "/data/music"

typedef enum {
    MEDIA_TYPE_MUSIC = 0,
    MEDIA_TYPE_VIDEO = 1,
    MEDIA_TYPE_IMAGE = 2,
} MediaType;

typedef enum {
    SCAN_IDLE = 0,
    SCAN_SCANNING,
    SCAN_DONE,
    SCAN_ERROR,
} ScanState;

typedef struct {
    int          uid;
    MediaType    media_type;
    char         title[MUSIC_MAX_TAG_LEN];
    char         artist[MUSIC_MAX_TAG_LEN];
    char         album[MUSIC_MAX_TAG_LEN];
    int          duration_ms;
    int          track_num;
    char         filepath[MUSIC_MAX_PATH_LEN];
    char         filename[MUSIC_MAX_TAG_LEN];
    char         device_name[MUSIC_MAX_PATH_LEN];
    char         folder_path[MUSIC_MAX_PATH_LEN];
    uint32_t     file_size;
    int          folder_index;
    int          id3_parsed;
} MusicInfo;

typedef struct {
    MusicInfo   *items;
    int          count;
} MusicList;

#define SCAN_PROGRESS_INTERVAL  8

typedef int (*scan_progress_fn)(int current_count, void *ctx);

typedef struct {
    int   uid;
    char  filepath[MUSIC_MAX_PATH_LEN];
} TrackRef;

typedef enum {
    PLAY_MODE_SEQUENTIAL = 0,
    PLAY_MODE_REPEAT_ALL = 1,
    PLAY_MODE_REPEAT_ONE = 2,
    PLAY_MODE_SHUFFLE    = 3,
} PlayMode;

typedef enum {
    PLAYER_STATE_IDLE           = 0,
    PLAYER_STATE_PLAYING        = 1,
    PLAYER_STATE_PAUSED         = 2,
    PLAYER_STATE_STOPPED        = 3,
    PLAYER_STATE_TRACK_FINISHED = 4,
    PLAYER_STATE_ERROR   = 4,
} PlayerState;

typedef void (*on_state_changed_fn)(PlayerState state, void *user_data);
typedef void (*on_track_changed_fn)(int index, const MusicInfo *info, void *user_data);
typedef void (*on_position_changed_fn)(int position_ms, int duration_ms, void *user_data);

typedef struct MusicPlayerContext MusicPlayerContext;

_Static_assert(sizeof(MusicInfo) == 2588, "MusicInfo layout drifted from the engine");
_Static_assert(sizeof(TrackRef) == 516, "TrackRef layout drifted from the engine");

#ifdef __cplusplus
}
#endif

#endif
