/*
 * hcn_mdb_bridge.h — Pure C interface to MPD's SimpleDatabase
 */
#ifndef HCN_MDB_BRIDGE_H
#define HCN_MDB_BRIDGE_H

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
    MPD_TAG_ARTIST = 0, MPD_TAG_ARTIST_SORT, MPD_TAG_ALBUM, MPD_TAG_ALBUM_SORT,
    MPD_TAG_ALBUM_ARTIST, MPD_TAG_ALBUM_ARTIST_SORT, MPD_TAG_TITLE, MPD_TAG_TITLE_SORT,
    MPD_TAG_TRACK, MPD_TAG_NAME, MPD_TAG_GENRE, MPD_TAG_MOOD, MPD_TAG_DATE,
    MPD_TAG_ORIGINAL_DATE, MPD_TAG_COMPOSER, MPD_TAG_COMPOSER_SORT,
    MPD_TAG_PERFORMER, MPD_TAG_CONDUCTOR, MPD_TAG_WORK, MPD_TAG_MOVEMENT,
    MPD_TAG_MOVEMENTNUMBER, MPD_TAG_SHOWMOVEMENT, MPD_TAG_ENSEMBLE,
    MPD_TAG_LOCATION, MPD_TAG_GROUPING, MPD_TAG_COMMENT, MPD_TAG_DISC,
    MPD_TAG_DISC_SUBTITLE, MPD_TAG_LABEL, MPD_TAG_COUNT
} mpd_tag_type_t;

typedef struct {
    const char *uri;
    time_t mtime;
    int duration_ms;
    int id3_parsed;    /* 0=not parsed, 1=ID3v2(software), 2=cmus(hardware-assisted) */
    const char *tags[MPD_TAG_COUNT];
} hcn_mdb_song_t;

typedef int (*mpd_song_visitor_fn)(const hcn_mdb_song_t *song, void *user_data);

hcn_mdb_t *hcn_mdb_open(const char *db_path);
void hcn_mdb_close(hcn_mdb_t *db);
int hcn_mdb_save(hcn_mdb_t *db);
int hcn_mdb_add_song(hcn_mdb_t *db, const hcn_mdb_song_t *info);
int hcn_mdb_remove_song(hcn_mdb_t *db, const char *uri);
int hcn_mdb_visit_all(hcn_mdb_t *db, mpd_song_visitor_fn visitor, void *user_data);
int hcn_mdb_visit_directory(hcn_mdb_t *db, const char *dir_uri, mpd_song_visitor_fn visitor, void *user_data);

/**
 * Page-based visit — skip first (page * page_size) songs, then visit at most page_size.
 *
 * @param db         MPD database handle
 * @param page       0-based page index
 * @param page_size  songs per page (e.g. 20)
 * @param visitor    callback for each song on this page
 * @param user_data  opaque context
 * @return number of songs visited on this page (0 = past end), -1 on error
 */
int hcn_mdb_visit_page(hcn_mdb_t *db, int page, int page_size,
                      mpd_song_visitor_fn visitor, void *user_data);

int hcn_mdb_song_count(hcn_mdb_t *db);
time_t hcn_mdb_get_mtime(hcn_mdb_t *db);
void hcn_mdb_clear(hcn_mdb_t *db);

#ifdef __cplusplus
}
#endif
#endif
