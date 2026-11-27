#ifndef HCN_MDB_H
#define HCN_MDB_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef HCN_MDB_TYPE_DEFINED
#define HCN_MDB_TYPE_DEFINED
typedef struct hcn_mdb hcn_mdb_t;
#endif

typedef enum {
    HCN_MDB_TAG_ARTIST = 0,
    HCN_MDB_TAG_ALBUM,
    HCN_MDB_TAG_ALBUM_ARTIST,
    HCN_MDB_TAG_TITLE,
    HCN_MDB_TAG_TRACK,
    HCN_MDB_TAG_GENRE,
    HCN_MDB_TAG_DATE,
    HCN_MDB_TAG_COMPOSER,
    HCN_MDB_TAG_DISC,
    HCN_MDB_TAG_COMMENT,
    HCN_MDB_TAG_COUNT
} hcn_mdb_tag_t;

typedef struct {
    const char *uri;
    time_t mtime;
    int duration_ms;
    int id3_parsed;
    const char *tags[HCN_MDB_TAG_COUNT];
} hcn_mdb_song_t;

typedef int (*hcn_mdb_visitor_fn)(const hcn_mdb_song_t *song, void *user_data);

hcn_mdb_t *hcn_mdb_open(const char *db_path);
void hcn_mdb_close(hcn_mdb_t *db);
int hcn_mdb_save(hcn_mdb_t *db);
int hcn_mdb_add_song(hcn_mdb_t *db, const hcn_mdb_song_t *info);
int hcn_mdb_remove_song(hcn_mdb_t *db, const char *uri);
int hcn_mdb_visit_all(hcn_mdb_t *db, hcn_mdb_visitor_fn visitor, void *user_data);
int hcn_mdb_visit_directory(hcn_mdb_t *db, const char *dir_uri, hcn_mdb_visitor_fn visitor, void *user_data);
int hcn_mdb_visit_page(hcn_mdb_t *db, int page, int page_size, hcn_mdb_visitor_fn visitor, void *user_data);
int hcn_mdb_song_count(hcn_mdb_t *db);
time_t hcn_mdb_get_mtime(hcn_mdb_t *db);
void hcn_mdb_clear(hcn_mdb_t *db);
int hcn_mdb_is_db_file(const char *path);

#ifdef __cplusplus
}
#endif
#endif
