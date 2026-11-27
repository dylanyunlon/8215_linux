#include "hcn_mdb.h"

#include <sqlite3.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define HCN_MDB_SCHEMA_VERSION 1

struct hcn_mdb {
    sqlite3 *db;
    sqlite3_stmt *ins;
    int in_txn;
};

static const char *k_schema =
    "CREATE TABLE IF NOT EXISTS songs ("
    "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  uri TEXT NOT NULL UNIQUE,"
    "  dir_path TEXT NOT NULL DEFAULT '',"
    "  filename TEXT NOT NULL DEFAULT '',"
    "  mtime INTEGER DEFAULT 0,"
    "  added INTEGER DEFAULT 0,"
    "  duration_ms INTEGER DEFAULT -1,"
    "  id3_parsed INTEGER DEFAULT 0,"
    "  tag_artist TEXT DEFAULT '',"
    "  tag_album TEXT DEFAULT '',"
    "  tag_title TEXT DEFAULT '',"
    "  tag_track TEXT DEFAULT '',"
    "  tag_genre TEXT DEFAULT '',"
    "  tag_date TEXT DEFAULT '',"
    "  tag_composer TEXT DEFAULT '',"
    "  tag_disc TEXT DEFAULT '',"
    "  tag_comment TEXT DEFAULT '',"
    "  tag_album_artist TEXT DEFAULT ''"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_songs_dir ON songs(dir_path);"
    "CREATE INDEX IF NOT EXISTS idx_songs_title ON songs(tag_title);"
    "CREATE INDEX IF NOT EXISTS idx_songs_artist ON songs(tag_artist);"
    "CREATE INDEX IF NOT EXISTS idx_songs_album ON songs(tag_album);"
    "CREATE TABLE IF NOT EXISTS meta (key TEXT PRIMARY KEY, value INTEGER);";

static const char *k_select =
    "SELECT uri, mtime, duration_ms, id3_parsed,"
    " tag_artist, tag_album, tag_album_artist, tag_title, tag_track,"
    " tag_genre, tag_date, tag_composer, tag_disc, tag_comment FROM songs ";

int hcn_mdb_is_db_file(const char *path)
{
    static const char magic[16] = "SQLite format 3";
    char buf[16];
    FILE *fp;
    size_t n;

    if (!path) return 0;
    fp = fopen(path, "rb");
    if (!fp) return 0;
    n = fread(buf, 1, sizeof(buf), fp);
    fclose(fp);
    return n == sizeof(buf) && memcmp(buf, magic, sizeof(buf)) == 0;
}

static int file_nonempty(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && st.st_size > 0;
}

static int exec(hcn_mdb_t *h, const char *sql)
{
    return sqlite3_exec(h->db, sql, NULL, NULL, NULL) == SQLITE_OK ? 0 : -1;
}

static int begin_write(hcn_mdb_t *h)
{
    if (h->in_txn) return 0;
    if (exec(h, "BEGIN IMMEDIATE;") != 0) return -1;
    h->in_txn = 1;
    return 0;
}

hcn_mdb_t *hcn_mdb_open(const char *db_path)
{
    hcn_mdb_t *h;
    sqlite3_stmt *st = NULL;
    const char *why = NULL;
    int ver = 0;

    if (!db_path || !db_path[0]) return NULL;
    if (file_nonempty(db_path) && !hcn_mdb_is_db_file(db_path)) return NULL;

    h = (hcn_mdb_t *)calloc(1, sizeof(*h));
    if (!h) return NULL;

    if (sqlite3_open_v2(db_path, &h->db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK)
        goto fail;
    sqlite3_busy_timeout(h->db, 3000);
    exec(h, "PRAGMA journal_mode=WAL;");
    exec(h, "PRAGMA synchronous=NORMAL;");
    if (exec(h, k_schema) != 0) goto fail;

    if (sqlite3_prepare_v2(h->db, "PRAGMA user_version;", -1, &st, NULL) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        ver = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    if (ver == 0) {
        char sql[48];
        snprintf(sql, sizeof(sql), "PRAGMA user_version=%d;", HCN_MDB_SCHEMA_VERSION);
        exec(h, sql);
    } else if (ver > HCN_MDB_SCHEMA_VERSION) {
        why = "schema version is newer than this library";
        goto fail;
    }

    if (sqlite3_prepare_v2(h->db,
            "INSERT OR REPLACE INTO songs(uri, dir_path, filename, mtime, added, duration_ms, id3_parsed,"
            " tag_artist, tag_album, tag_album_artist, tag_title, tag_track,"
            " tag_genre, tag_date, tag_composer, tag_disc, tag_comment)"
            " VALUES(?1, ?2, ?3, ?4, strftime('%s','now'), ?5, ?6,"
            " ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15, ?16);",
            -1, &h->ins, NULL) != SQLITE_OK)
        goto fail;

    return h;

fail:
    fprintf(stderr, "[hcn_mdb] open failed: %s: %s\n", db_path,
            why ? why : (h->db ? sqlite3_errmsg(h->db) : "out of memory"));
    if (h->ins) sqlite3_finalize(h->ins);
    if (h->db) sqlite3_close(h->db);
    free(h);
    return NULL;
}

void hcn_mdb_close(hcn_mdb_t *h)
{
    if (!h) return;
    if (h->in_txn) exec(h, "ROLLBACK;");
    sqlite3_finalize(h->ins);
    sqlite3_close(h->db);
    free(h);
}

int hcn_mdb_save(hcn_mdb_t *h)
{
    if (!h) return -1;
    if (!h->in_txn) return 0;
    if (exec(h, "INSERT OR REPLACE INTO meta(key, value) VALUES('updated', strftime('%s','now'));") != 0 ||
        exec(h, "COMMIT;") != 0) {
        fprintf(stderr, "[hcn_mdb] save failed: %s\n", sqlite3_errmsg(h->db));
        exec(h, "ROLLBACK;");
        h->in_txn = 0;
        return -1;
    }
    h->in_txn = 0;
    return 0;
}

static const char *tag_or_empty(const hcn_mdb_song_t *s, hcn_mdb_tag_t t)
{
    return s->tags[t] ? s->tags[t] : "";
}

int hcn_mdb_add_song(hcn_mdb_t *h, const hcn_mdb_song_t *s)
{
    const char *slash;
    int rc, i;

    if (!h || !s || !s->uri || !s->uri[0]) return -1;
    if (begin_write(h) != 0) return -1;

    slash = strrchr(s->uri, '/');
    sqlite3_reset(h->ins);
    sqlite3_clear_bindings(h->ins);
    sqlite3_bind_text(h->ins, 1, s->uri, -1, SQLITE_STATIC);
    if (slash)
        sqlite3_bind_text(h->ins, 2, s->uri, (int)(slash - s->uri), SQLITE_STATIC);
    else
        sqlite3_bind_text(h->ins, 2, "", 0, SQLITE_STATIC);
    sqlite3_bind_text(h->ins, 3, slash ? slash + 1 : s->uri, -1, SQLITE_STATIC);
    sqlite3_bind_int64(h->ins, 4, (sqlite3_int64)s->mtime);
    sqlite3_bind_int(h->ins, 5, s->duration_ms);
    sqlite3_bind_int(h->ins, 6, s->id3_parsed);
    for (i = 0; i < HCN_MDB_TAG_COUNT; i++)
        sqlite3_bind_text(h->ins, 7 + i, tag_or_empty(s, (hcn_mdb_tag_t)i), -1, SQLITE_STATIC);

    rc = sqlite3_step(h->ins);
    sqlite3_reset(h->ins);
    return rc == SQLITE_DONE ? 0 : -1;
}

int hcn_mdb_remove_song(hcn_mdb_t *h, const char *uri)
{
    sqlite3_stmt *st = NULL;
    int rc;

    if (!h || !uri) return -1;
    if (begin_write(h) != 0) return -1;
    if (sqlite3_prepare_v2(h->db, "DELETE FROM songs WHERE uri = ?1;", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(st, 1, uri, -1, SQLITE_STATIC);
    rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(h->db) > 0 ? 0 : -1;
}

void hcn_mdb_clear(hcn_mdb_t *h)
{
    if (!h) return;
    if (begin_write(h) != 0) return;
    exec(h, "DELETE FROM songs;");
}

static int visit_stmt(sqlite3_stmt *st, hcn_mdb_visitor_fn visitor, void *user_data)
{
    hcn_mdb_song_t s;
    int count = 0, i, rc;

    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        memset(&s, 0, sizeof(s));
        s.uri = (const char *)sqlite3_column_text(st, 0);
        s.mtime = (time_t)sqlite3_column_int64(st, 1);
        s.duration_ms = sqlite3_column_int(st, 2);
        s.id3_parsed = sqlite3_column_int(st, 3);
        for (i = 0; i < HCN_MDB_TAG_COUNT; i++) {
            const char *v = (const char *)sqlite3_column_text(st, 4 + i);
            s.tags[i] = (v && v[0]) ? v : NULL;
        }
        count++;
        if (visitor(&s, user_data) != 0) return count;
    }
    return rc == SQLITE_DONE ? count : -1;
}

static int visit_sql(hcn_mdb_t *h, const char *tail, const char *text_arg,
                     sqlite3_int64 a, sqlite3_int64 b,
                     hcn_mdb_visitor_fn visitor, void *user_data)
{
    sqlite3_stmt *st = NULL;
    char sql[512];
    int ret;

    snprintf(sql, sizeof(sql), "%s%s", k_select, tail);
    if (sqlite3_prepare_v2(h->db, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    if (text_arg) {
        sqlite3_bind_text(st, 1, text_arg, -1, SQLITE_STATIC);
    } else if (a >= 0) {
        sqlite3_bind_int64(st, 1, a);
        sqlite3_bind_int64(st, 2, b);
    }
    ret = visit_stmt(st, visitor, user_data);
    sqlite3_finalize(st);
    return ret;
}

int hcn_mdb_visit_all(hcn_mdb_t *h, hcn_mdb_visitor_fn visitor, void *user_data)
{
    if (!h || !visitor) return -1;
    return visit_sql(h, "ORDER BY id;", NULL, -1, 0, visitor, user_data);
}

int hcn_mdb_visit_directory(hcn_mdb_t *h, const char *dir_uri, hcn_mdb_visitor_fn visitor, void *user_data)
{
    char dir[1024];
    size_t n;

    if (!h || !visitor) return -1;
    if (!dir_uri || !dir_uri[0]) return hcn_mdb_visit_all(h, visitor, user_data);

    n = strlen(dir_uri);
    if (n >= sizeof(dir)) return -1;
    memcpy(dir, dir_uri, n + 1);
    while (n > 1 && dir[n - 1] == '/') dir[--n] = '\0';

    return visit_sql(h,
        "WHERE dir_path = ?1 OR substr(dir_path, 1, length(?1) + 1) = ?1 || '/' ORDER BY id;",
        dir, -1, 0, visitor, user_data);
}

int hcn_mdb_visit_page(hcn_mdb_t *h, int page, int page_size, hcn_mdb_visitor_fn visitor, void *user_data)
{
    if (!h || !visitor || page < 0 || page_size <= 0) return -1;
    return visit_sql(h, "ORDER BY id LIMIT ?1 OFFSET ?2;", NULL,
                     (sqlite3_int64)page_size, (sqlite3_int64)page * page_size,
                     visitor, user_data);
}

int hcn_mdb_song_count(hcn_mdb_t *h)
{
    sqlite3_stmt *st = NULL;
    int n = 0;

    if (!h) return 0;
    if (sqlite3_prepare_v2(h->db, "SELECT COUNT(*) FROM songs;", -1, &st, NULL) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return n;
}

time_t hcn_mdb_get_mtime(hcn_mdb_t *h)
{
    sqlite3_stmt *st = NULL;
    time_t t = 0;

    if (!h) return 0;
    if (sqlite3_prepare_v2(h->db, "SELECT value FROM meta WHERE key = 'updated';", -1, &st, NULL) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        t = (time_t)sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return t;
}
