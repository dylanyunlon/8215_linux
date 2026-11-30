#ifndef MUSIC_SCANNER_H
#define MUSIC_SCANNER_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef HCN_MDB_TYPE_DEFINED
#define HCN_MDB_TYPE_DEFINED
typedef struct hcn_mdb hcn_mdb_t;
#endif

#define MUSIC_INIT_CAPACITY   512
#define MUSIC_GROW_FACTOR     2
#define MUSIC_MAX_FILES       65536
#define MUSIC_MAX_PATH_LEN    512
#define MUSIC_MAX_TAG_LEN     256
#define MUSIC_DB_PATH         "/data/music/music.db"
#define MUSIC_DB_DIR          "/data/music"

#define MUSIC_EXT_MP3         ".mp3"
#define MUSIC_EXT_WAV         ".wav"
#define MUSIC_EXT_FLAC        ".flac"
#define MUSIC_EXT_AAC         ".aac"
#define MUSIC_EXT_OGG         ".ogg"
#define MUSIC_EXT_WMA         ".wma"
#define MUSIC_EXT_M4A         ".m4a"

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

#ifdef __cplusplus
}

#include <vector>

struct MusicList {

    MusicInfo   *items;
    int          count;

    std::vector<MusicInfo>  vec;

    ScanState    state;
    char         scan_path[MUSIC_MAX_PATH_LEN];

    void sync_view() {
        items = vec.empty() ? nullptr : vec.data();
        count = static_cast<int>(vec.size());
    }

    int capacity() const { return static_cast<int>(vec.capacity()); }
};

extern "C" {
#else

typedef struct {
    MusicInfo   *items;
    int          count;
    int          capacity;
    ScanState    state;
    char         scan_path[MUSIC_MAX_PATH_LEN];
} MusicList;
#endif

MusicList *music_list_create(int capacity);

void music_list_destroy(MusicList *list);

void music_list_swap_contents(MusicList *dst, MusicList *src);

int music_list_append(MusicList *list, const MusicInfo *info);

int music_scan_directory(MusicList *list, const char *dir_path);

#define SCAN_PROGRESS_INTERVAL  8

typedef int (*scan_progress_fn)(int current_count, void *ctx);

int music_scan_directory_cancellable(
        MusicList *list,
        const char *dir_path,
        const volatile int *cancel_flag,
        int expected_gen,
        scan_progress_fn progress_cb,
        void *cb_ctx);

bool music_is_audio_file(const char *filename);

int music_parse_id3v2(const char *filepath, MusicInfo *info);

int music_db_save_text(const MusicList *list, const char *db_path);

int music_db_load_text(MusicList *list, const char *db_path);

int music_db_save(const MusicList *list, const char *db_path);

int music_db_load(MusicList *list, const char *db_path);

int music_db_query_by_device(const char *db_path, const char *device_name,
                             MusicList *list);

int music_db_query_by_title(const char *db_path, const char *title,
                            MusicList *list);

int music_db_query_by_artist(const char *db_path, const char *artist,
                             MusicList *list);

int music_db_query_by_album(const char *db_path, const char *album,
                            MusicList *list);

int music_db_query_by_filepath(const char *db_path, const char *filepath,
                               MusicList *list);

int music_scan_set_cache(const char *db_path);

int music_scan_to_hcn_mdb(hcn_mdb_t *db, const char *dir_path);

int music_scan_to_hcn_mdb_cancellable(
        hcn_mdb_t *db,
        const char *dir_path,
        const volatile int *cancel_flag,
        int expected_gen,
        scan_progress_fn progress_cb,
        void *cb_ctx);

#define MUSIC_PAGE_SIZE  20

int music_db_load_page(hcn_mdb_t *db, int page, int page_size, MusicList *list);

int music_db_get_total_count(hcn_mdb_t *db);

#ifdef __cplusplus
}
#endif

#endif
