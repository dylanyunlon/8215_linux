#if defined(USE_HCN_SQLITE) && !defined(USE_HCN_MDB)

#include "music_scanner.h"

#include <sqlite3.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define DB_SCHEMA_VERSION 1

static const char *k_create_sql =
    "CREATE TABLE IF NOT EXISTS songs ("
    " uid INTEGER, type INTEGER, title TEXT, artist TEXT, album TEXT,"
    " duration INTEGER, track INTEGER, path TEXT, filename TEXT,"
    " device TEXT, size INTEGER);"
    "CREATE INDEX IF NOT EXISTS idx_songs_path ON songs(path);";

static bool is_sqlite_file(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    char magic[16];
    size_t n = fread(magic, 1, sizeof(magic), fp);
    fclose(fp);
    return n == sizeof(magic) && memcmp(magic, "SQLite format 3", 15) == 0;
}

static void make_parent_dir(const char *path)
{
    char dir[MUSIC_MAX_PATH_LEN];
    strncpy(dir, path, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = '\0';
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        mkdir(dir, 0755);
    }
}

static void copy_text(char *dst, size_t cap, const unsigned char *src)
{
    if (!src) { dst[0] = '\0'; return; }
    strncpy(dst, (const char *)src, cap - 1);
    dst[cap - 1] = '\0';
}

static int fill_from_stmt(sqlite3_stmt *st, MusicList *list)
{
    list->vec.clear();
    list->sync_view();

    while (sqlite3_step(st) == SQLITE_ROW) {
        if ((int)list->vec.size() >= MUSIC_MAX_FILES) {
            fprintf(stderr, "[MusicDB] Safety ceiling reached: %d records\n", MUSIC_MAX_FILES);
            break;
        }
        list->vec.emplace_back();
        MusicInfo *m = &list->vec.back();
        memset(m, 0, sizeof(*m));

        m->uid = sqlite3_column_int(st, 0);
        m->media_type = (MediaType)sqlite3_column_int(st, 1);
        copy_text(m->title, sizeof(m->title), sqlite3_column_text(st, 2));
        copy_text(m->artist, sizeof(m->artist), sqlite3_column_text(st, 3));
        copy_text(m->album, sizeof(m->album), sqlite3_column_text(st, 4));
        m->duration_ms = sqlite3_column_int(st, 5);
        m->track_num = sqlite3_column_int(st, 6);
        copy_text(m->filepath, sizeof(m->filepath), sqlite3_column_text(st, 7));
        copy_text(m->filename, sizeof(m->filename), sqlite3_column_text(st, 8));
        copy_text(m->device_name, sizeof(m->device_name), sqlite3_column_text(st, 9));
        m->file_size = (uint32_t)sqlite3_column_int64(st, 10);
        m->folder_index = 0;
    }
    list->sync_view();
    list->state = SCAN_DONE;
    return list->count;
}

static const char *k_select_all =
    "SELECT uid,type,title,artist,album,duration,track,path,filename,device,size FROM songs";

static int query_where(const char *db_path, const char *where, const char *bind, MusicList *list)
{
    if (!db_path || !list) return -1;
    if (!is_sqlite_file(db_path)) return -1;

    sqlite3 *db = NULL;
    if (sqlite3_open_v2(db_path, &db, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return -1;
    }

    char sql[512];
    snprintf(sql, sizeof(sql), "%s WHERE %s ORDER BY rowid", k_select_all, where);

    sqlite3_stmt *st = NULL;
    int rc = -1;
    if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) == SQLITE_OK) {
        if (bind) sqlite3_bind_text(st, 1, bind, -1, SQLITE_TRANSIENT);
        rc = fill_from_stmt(st, list);
    }
    if (st) sqlite3_finalize(st);
    sqlite3_close(db);
    return rc;
}

static void escape_like(const char *in, char *out, size_t cap)
{
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 3 < cap; i++) {
        if (in[i] == '%' || in[i] == '_' || in[i] == '\\') out[j++] = '\\';
        out[j++] = in[i];
    }
    out[j] = '\0';
}

static int query_like(const char *db_path, const char *column, const char *needle, MusicList *list)
{
    if (!needle) return -1;
    char esc[MUSIC_MAX_TAG_LEN * 2 + 4];
    char pattern[MUSIC_MAX_TAG_LEN * 2 + 8];
    escape_like(needle, esc, sizeof(esc));
    snprintf(pattern, sizeof(pattern), "%%%s%%", esc);

    char where[96];
    snprintf(where, sizeof(where), "%s LIKE ?1 ESCAPE '\\'", column);
    return query_where(db_path, where, pattern, list);
}

extern "C" {

int music_db_save(const MusicList *list, const char *db_path)
{
    if (!list || !db_path) return -1;

    make_parent_dir(db_path);

    if (access(db_path, F_OK) == 0 && !is_sqlite_file(db_path)) {
        unlink(db_path);
    }

    sqlite3 *db = NULL;
    sqlite3_stmt *ins = NULL;
    int ok = 0;

    if (sqlite3_open_v2(db_path, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK) goto done;
    sqlite3_busy_timeout(db, 3000);
    sqlite3_exec(db, "PRAGMA synchronous=NORMAL;", NULL, NULL, NULL);
    if (sqlite3_exec(db, k_create_sql, NULL, NULL, NULL) != SQLITE_OK) goto done;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) goto done;
    if (sqlite3_exec(db, "DELETE FROM songs;", NULL, NULL, NULL) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        goto done;
    }

    if (sqlite3_prepare_v2(db,
            "INSERT INTO songs(uid,type,title,artist,album,duration,track,path,filename,device,size)"
            " VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11)", -1, &ins, NULL) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        goto done;
    }

    for (int i = 0; i < list->count; i++) {
        const MusicInfo *m = &list->items[i];
        sqlite3_reset(ins);
        sqlite3_bind_int(ins, 1, m->uid);
        sqlite3_bind_int(ins, 2, (int)m->media_type);
        sqlite3_bind_text(ins, 3, m->title, -1, SQLITE_STATIC);
        sqlite3_bind_text(ins, 4, m->artist, -1, SQLITE_STATIC);
        sqlite3_bind_text(ins, 5, m->album, -1, SQLITE_STATIC);
        sqlite3_bind_int(ins, 6, m->duration_ms);
        sqlite3_bind_int(ins, 7, m->track_num);
        sqlite3_bind_text(ins, 8, m->filepath, -1, SQLITE_STATIC);
        sqlite3_bind_text(ins, 9, m->filename, -1, SQLITE_STATIC);
        sqlite3_bind_text(ins, 10, m->device_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(ins, 11, (sqlite3_int64)m->file_size);
        if (sqlite3_step(ins) != SQLITE_DONE) {
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            goto done;
        }
    }

    if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        goto done;
    }
    ok = 1;

done:
    if (ins) sqlite3_finalize(ins);
    if (db) sqlite3_close(db);

    if (ok) {
        printf("[MusicDB] SQLite saved: %d records -> %s\n", list->count, db_path);
        return 0;
    }
    fprintf(stderr, "[MusicDB] SQLite save failed (%s), falling back to text: %s\n",
            db ? "write error" : "open error", db_path);
    unlink(db_path);
    return music_db_save_text(list, db_path);
}

int music_db_load(MusicList *list, const char *db_path)
{
    if (!list || !db_path) return -1;

    if (!is_sqlite_file(db_path)) {
        return music_db_load_text(list, db_path);
    }

    sqlite3 *db = NULL;
    if (sqlite3_open_v2(db_path, &db, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return -1;
    }

    char sql[256];
    snprintf(sql, sizeof(sql), "%s ORDER BY rowid", k_select_all);

    sqlite3_stmt *st = NULL;
    int rc = -1;
    if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) == SQLITE_OK) {
        rc = fill_from_stmt(st, list);
        printf("[MusicDB] SQLite loaded: %d records from %s\n", rc, db_path);
    }
    if (st) sqlite3_finalize(st);
    sqlite3_close(db);
    return rc;
}

int music_db_query_by_device(const char *db_path, const char *device_name, MusicList *list)
{
    if (!device_name) return -1;
    return query_where(db_path, "substr(device,1,length(?1))=?1", device_name, list);
}

int music_db_query_by_title(const char *db_path, const char *title, MusicList *list)
{
    return query_like(db_path, "title", title, list);
}

int music_db_query_by_artist(const char *db_path, const char *artist, MusicList *list)
{
    return query_like(db_path, "artist", artist, list);
}

int music_db_query_by_album(const char *db_path, const char *album, MusicList *list)
{
    return query_like(db_path, "album", album, list);
}

int music_db_query_by_filepath(const char *db_path, const char *filepath, MusicList *list)
{
    if (!filepath) return -1;
    return query_where(db_path, "path=?1", filepath, list);
}

}

#endif
