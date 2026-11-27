#include "hcn_mdb.h"

#include <sqlite3.h>

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HCN_MDB_SCHEMA_VERSION 2

struct hcn_mdb {
    sqlite3 *db;
    sqlite3_stmt *ins;
    sqlite3_stmt *find;
    int in_txn;
    int flags;
};

static const char *const k_tag_col[HCN_MDB_TAG_COUNT] = {
    "tag_artist", "tag_album", "tag_album_artist", "tag_title", "tag_track",
    "tag_genre", "tag_date", "tag_composer", "tag_disc", "tag_comment",
    "tag_title_sort", "tag_artist_sort", "tag_album_sort"
};

static const char *k_schema_v1 =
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

static const char *const k_migrations[HCN_MDB_SCHEMA_VERSION + 1] = {
    NULL,
    NULL,
    "ALTER TABLE songs ADD COLUMN file_size INTEGER DEFAULT 0;"
    "ALTER TABLE songs ADD COLUMN tag_title_sort TEXT DEFAULT '';"
    "ALTER TABLE songs ADD COLUMN tag_artist_sort TEXT DEFAULT '';"
    "ALTER TABLE songs ADD COLUMN tag_album_sort TEXT DEFAULT '';"
    "CREATE TABLE IF NOT EXISTS user_song ("
    "  uri TEXT PRIMARY KEY,"
    "  favorite INTEGER NOT NULL DEFAULT 0,"
    "  fav_time INTEGER NOT NULL DEFAULT 0,"
    "  play_count INTEGER NOT NULL DEFAULT 0,"
    "  last_played INTEGER NOT NULL DEFAULT 0,"
    "  play_seq INTEGER NOT NULL DEFAULT 0,"
    "  resume_ms INTEGER NOT NULL DEFAULT -1"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_user_fav ON user_song(favorite, fav_time);"
    "CREATE INDEX IF NOT EXISTS idx_user_recent ON user_song(play_seq);"
};

static char g_cols[1024];
static char g_cols_s[1024];

static pthread_once_t g_cols_once = PTHREAD_ONCE_INIT;

static void build_cols_once(void)
{
    char *a = g_cols, *b = g_cols_s;
    size_t na = sizeof(g_cols), nb = sizeof(g_cols_s);
    int i, n;

    n = snprintf(a, na, "uri, mtime, duration_ms, id3_parsed, file_size");
    a += n; na -= (size_t)n;
    n = snprintf(b, nb, "s.uri, s.mtime, s.duration_ms, s.id3_parsed, s.file_size");
    b += n; nb -= (size_t)n;
    for (i = 0; i < HCN_MDB_TAG_COUNT; i++) {
        n = snprintf(a, na, ", %s", k_tag_col[i]);
        a += n; na -= (size_t)n;
        n = snprintf(b, nb, ", s.%s", k_tag_col[i]);
        b += n; nb -= (size_t)n;
    }
}

static void build_cols(void)
{
    pthread_once(&g_cols_once, build_cols_once);
}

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

static void move_aside(const char *path)
{
    char buf[1100];

    snprintf(buf, sizeof(buf), "%s.bad", path);
    if (rename(path, buf) != 0) unlink(path);
    snprintf(buf, sizeof(buf), "%s-wal", path);
    unlink(buf);
    snprintf(buf, sizeof(buf), "%s-shm", path);
    unlink(buf);
    snprintf(buf, sizeof(buf), "%s-journal", path);
    unlink(buf);
    fprintf(stderr, "[hcn_mdb] unusable database moved aside: %s.bad\n", path);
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

static int query_int(hcn_mdb_t *h, const char *sql, const char *arg, int dflt)
{
    sqlite3_stmt *st = NULL;
    int v = dflt;

    if (sqlite3_prepare_v2(h->db, sql, -1, &st, NULL) != SQLITE_OK) return dflt;
    if (arg) sqlite3_bind_text(st, 1, arg, -1, SQLITE_STATIC);
    if (sqlite3_step(st) == SQLITE_ROW) v = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return v;
}

static int healthy(sqlite3 *db)
{
    sqlite3_stmt *st = NULL;
    int ok = 0;

    if (sqlite3_prepare_v2(db, "PRAGMA quick_check;", -1, &st, NULL) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW) {
        const unsigned char *r = sqlite3_column_text(st, 0);
        ok = r && strcmp((const char *)r, "ok") == 0;
    }
    sqlite3_finalize(st);
    return ok;
}

static int migrate(hcn_mdb_t *h, const char **why)
{
    int ver, v, fresh;
    char sql[48];

    if (exec(h, k_schema_v1) != 0) { *why = sqlite3_errmsg(h->db); return -1; }
    ver = query_int(h, "PRAGMA user_version;", NULL, -1);
    if (ver < 0) { *why = "cannot read schema version"; return -1; }
    fresh = (ver == 0);
    if (ver == 0) ver = 1;
    if (ver > HCN_MDB_SCHEMA_VERSION) { *why = "schema version is newer than this library"; return -1; }

    for (v = ver + 1; v <= HCN_MDB_SCHEMA_VERSION; v++) {
        if (exec(h, "BEGIN IMMEDIATE;") != 0) { *why = sqlite3_errmsg(h->db); return -1; }
        snprintf(sql, sizeof(sql), "PRAGMA user_version=%d;", v);
        if (exec(h, k_migrations[v]) != 0 || exec(h, sql) != 0) {
            *why = sqlite3_errmsg(h->db);
            exec(h, "ROLLBACK;");
            return -1;
        }
        if (exec(h, "COMMIT;") != 0) { *why = sqlite3_errmsg(h->db); exec(h, "ROLLBACK;"); return -1; }
        ver = v;
    }
    if (fresh) {
        snprintf(sql, sizeof(sql), "PRAGMA user_version=%d;", ver);
        exec(h, sql);
    }
    return 0;
}

static int prepare_stmts(hcn_mdb_t *h)
{
    char sql[1600];
    char *p = sql;
    size_t n = sizeof(sql);
    int i, k;

    k = snprintf(p, n, "INSERT OR REPLACE INTO songs(uri, dir_path, filename, mtime, added, duration_ms, id3_parsed, file_size");
    p += k; n -= (size_t)k;
    for (i = 0; i < HCN_MDB_TAG_COUNT; i++) { k = snprintf(p, n, ", %s", k_tag_col[i]); p += k; n -= (size_t)k; }
    k = snprintf(p, n, ") VALUES(?1, ?2, ?3, ?4, strftime('%%s','now'), ?5, ?6, ?7");
    p += k; n -= (size_t)k;
    for (i = 0; i < HCN_MDB_TAG_COUNT; i++) { k = snprintf(p, n, ", ?%d", 8 + i); p += k; n -= (size_t)k; }
    snprintf(p, n, ");");
    if (sqlite3_prepare_v2(h->db, sql, -1, &h->ins, NULL) != SQLITE_OK) return -1;

    snprintf(sql, sizeof(sql), "SELECT %s FROM songs WHERE uri = ?1;", g_cols);
    if (sqlite3_prepare_v2(h->db, sql, -1, &h->find, NULL) != SQLITE_OK) return -1;
    return 0;
}

static void close_handle(hcn_mdb_t *h)
{
    if (h->find) sqlite3_finalize(h->find);
    if (h->ins) sqlite3_finalize(h->ins);
    if (h->db) sqlite3_close(h->db);
    h->find = h->ins = NULL;
    h->db = NULL;
}

static int try_open(hcn_mdb_t *h, const char *db_path, const char **why, int *corrupt)
{
    *corrupt = 0;
    if (sqlite3_open_v2(db_path, &h->db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK) {
        *why = h->db ? sqlite3_errmsg(h->db) : "out of memory";
        return -1;
    }
    sqlite3_busy_timeout(h->db, 3000);
    exec(h, "PRAGMA journal_mode=WAL;");
    exec(h, "PRAGMA synchronous=NORMAL;");
    if (!healthy(h->db)) {
        int ec = sqlite3_errcode(h->db);
        if (ec == SQLITE_BUSY || ec == SQLITE_LOCKED || ec == SQLITE_CANTOPEN || ec == SQLITE_IOERR) {
            *why = sqlite3_errmsg(h->db);
            return -1;
        }
        *corrupt = 1;
        *why = "integrity check failed";
        return -1;
    }
    if (migrate(h, why) != 0) return -1;
    if (prepare_stmts(h) != 0) { *why = sqlite3_errmsg(h->db); return -1; }
    return 0;
}

hcn_mdb_t *hcn_mdb_open(const char *db_path)
{
    hcn_mdb_t *h;
    const char *why = NULL;
    int corrupt = 0;

    if (!db_path || !db_path[0]) return NULL;
    build_cols();

    h = (hcn_mdb_t *)calloc(1, sizeof(*h));
    if (!h) return NULL;

    if (file_nonempty(db_path) && !hcn_mdb_is_db_file(db_path)) {
        move_aside(db_path);
        h->flags |= HCN_MDB_OPEN_RECOVERED;
    }

    if (try_open(h, db_path, &why, &corrupt) != 0) {
        close_handle(h);
        if (!corrupt) goto fail;
        move_aside(db_path);
        h->flags |= HCN_MDB_OPEN_RECOVERED;
        if (try_open(h, db_path, &why, &corrupt) != 0) {
            close_handle(h);
            goto fail;
        }
    }
    return h;

fail:
    fprintf(stderr, "[hcn_mdb] open failed: %s: %s\n", db_path, why ? why : "unknown error");
    free(h);
    return NULL;
}

int hcn_mdb_open_flags(hcn_mdb_t *h)
{
    return h ? h->flags : 0;
}

void hcn_mdb_close(hcn_mdb_t *h)
{
    if (!h) return;
    if (h->in_txn) exec(h, "ROLLBACK;");
    close_handle(h);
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
    sqlite3_bind_int64(h->ins, 7, (sqlite3_int64)s->file_size);
    for (i = 0; i < HCN_MDB_TAG_COUNT; i++)
        sqlite3_bind_text(h->ins, 8 + i, s->tags[i] ? s->tags[i] : "", -1, SQLITE_STATIC);

    rc = sqlite3_step(h->ins);
    sqlite3_reset(h->ins);
    return rc == SQLITE_DONE ? 0 : -1;
}

static int exec_uri(hcn_mdb_t *h, const char *sql, const char *uri, int has_int, int ival)
{
    sqlite3_stmt *st = NULL;
    int rc;

    if (sqlite3_prepare_v2(h->db, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, uri, -1, SQLITE_STATIC);
    if (has_int) sqlite3_bind_int(st, 2, ival);
    rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? 0 : -1;
}

int hcn_mdb_remove_song(hcn_mdb_t *h, const char *uri)
{
    if (!h || !uri) return -1;
    if (begin_write(h) != 0) return -1;
    if (exec_uri(h, "DELETE FROM songs WHERE uri = ?1;", uri, 0, 0) != 0) return -1;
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
        s.file_size = (int64_t)sqlite3_column_int64(st, 4);
        for (i = 0; i < HCN_MDB_TAG_COUNT; i++) {
            const char *v = (const char *)sqlite3_column_text(st, 5 + i);
            s.tags[i] = (v && v[0]) ? v : NULL;
        }
        count++;
        if (visitor(&s, user_data) != 0) return count;
    }
    return rc == SQLITE_DONE ? count : -1;
}

typedef struct {
    int kind;
    const char *text;
    sqlite3_int64 a, b;
} bind_t;

static int visit_sql(hcn_mdb_t *h, const char *sql, const bind_t *bd,
                     hcn_mdb_visitor_fn visitor, void *user_data)
{
    sqlite3_stmt *st = NULL;
    int ret;

    if (sqlite3_prepare_v2(h->db, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    if (bd && bd->kind == 1) sqlite3_bind_text(st, 1, bd->text, -1, SQLITE_STATIC);
    if (bd && bd->kind == 2) { sqlite3_bind_int64(st, 1, bd->a); sqlite3_bind_int64(st, 2, bd->b); }
    ret = visit_stmt(st, visitor, user_data);
    sqlite3_finalize(st);
    return ret;
}

int hcn_mdb_find(hcn_mdb_t *h, const char *uri, hcn_mdb_visitor_fn visitor, void *user_data)
{
    int ret;

    if (!h || !uri || !visitor) return -1;
    sqlite3_reset(h->find);
    sqlite3_bind_text(h->find, 1, uri, -1, SQLITE_STATIC);
    ret = visit_stmt(h->find, visitor, user_data);
    sqlite3_reset(h->find);
    return ret < 0 ? -1 : (ret > 0 ? 1 : 0);
}

int hcn_mdb_visit_all(hcn_mdb_t *h, hcn_mdb_visitor_fn visitor, void *user_data)
{
    char sql[1200];

    if (!h || !visitor) return -1;
    snprintf(sql, sizeof(sql), "SELECT %s FROM songs ORDER BY id;", g_cols);
    return visit_sql(h, sql, NULL, visitor, user_data);
}

int hcn_mdb_visit_directory(hcn_mdb_t *h, const char *dir_uri, hcn_mdb_visitor_fn visitor, void *user_data)
{
    char dir[1024], sql[1300];
    bind_t bd;
    size_t n;

    if (!h || !visitor) return -1;
    if (!dir_uri || !dir_uri[0]) return hcn_mdb_visit_all(h, visitor, user_data);

    n = strlen(dir_uri);
    if (n >= sizeof(dir)) return -1;
    memcpy(dir, dir_uri, n + 1);
    while (n > 1 && dir[n - 1] == '/') dir[--n] = '\0';

    snprintf(sql, sizeof(sql),
             "SELECT %s FROM songs WHERE dir_path = ?1 OR substr(dir_path, 1, length(?1) + 1) = ?1 || '/' ORDER BY id;",
             g_cols);
    bd.kind = 1; bd.text = dir;
    return visit_sql(h, sql, &bd, visitor, user_data);
}

int hcn_mdb_visit_page(hcn_mdb_t *h, int page, int page_size, hcn_mdb_visitor_fn visitor, void *user_data)
{
    char sql[1200];
    bind_t bd;

    if (!h || !visitor || page < 0 || page_size <= 0) return -1;
    snprintf(sql, sizeof(sql), "SELECT %s FROM songs ORDER BY id LIMIT ?1 OFFSET ?2;", g_cols);
    bd.kind = 2; bd.a = page_size; bd.b = (sqlite3_int64)page * page_size;
    return visit_sql(h, sql, &bd, visitor, user_data);
}

int hcn_mdb_song_count(hcn_mdb_t *h)
{
    return h ? query_int(h, "SELECT COUNT(*) FROM songs;", NULL, 0) : 0;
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

static const char *sort_expr(hcn_mdb_tag_t tag)
{
    switch (tag) {
    case HCN_MDB_TAG_ARTIST:
        return "MIN(CASE WHEN tag_artist_sort <> '' THEN tag_artist_sort ELSE tag_artist END)";
    case HCN_MDB_TAG_ALBUM:
        return "MIN(CASE WHEN tag_album_sort <> '' THEN tag_album_sort ELSE tag_album END)";
    default:
        return NULL;
    }
}

static int browsable(hcn_mdb_tag_t tag)
{
    return tag == HCN_MDB_TAG_ARTIST || tag == HCN_MDB_TAG_ALBUM || tag == HCN_MDB_TAG_ALBUM_ARTIST ||
           tag == HCN_MDB_TAG_GENRE || tag == HCN_MDB_TAG_COMPOSER || tag == HCN_MDB_TAG_DATE;
}

int hcn_mdb_visit_tag_values(hcn_mdb_t *h, hcn_mdb_tag_t tag, hcn_mdb_value_visitor_fn visitor, void *user_data)
{
    sqlite3_stmt *st = NULL;
    char sql[512];
    const char *col, *se;
    int count = 0, rc;

    if (!h || !visitor || !browsable(tag)) return -1;
    col = k_tag_col[tag];
    se = sort_expr(tag);
    snprintf(sql, sizeof(sql),
             "SELECT %s, COUNT(*) FROM songs WHERE %s <> '' GROUP BY %s ORDER BY %s COLLATE NOCASE, %s;",
             col, col, col, se ? se : col, col);
    if (sqlite3_prepare_v2(h->db, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        count++;
        if (visitor((const char *)sqlite3_column_text(st, 0), sqlite3_column_int(st, 1), user_data) != 0) {
            rc = SQLITE_DONE;
            break;
        }
    }
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? count : -1;
}

#define TRACK_ORDER \
    "CASE WHEN s.tag_album_sort <> '' THEN s.tag_album_sort ELSE s.tag_album END COLLATE NOCASE," \
    " CAST(s.tag_disc AS INTEGER), CAST(s.tag_track AS INTEGER)," \
    " CASE WHEN s.tag_title_sort <> '' THEN s.tag_title_sort ELSE s.tag_title END COLLATE NOCASE, s.id"

int hcn_mdb_visit_by_tag(hcn_mdb_t *h, hcn_mdb_tag_t tag, const char *value, hcn_mdb_visitor_fn visitor, void *user_data)
{
    char sql[1600];
    bind_t bd;

    if (!h || !visitor || !value || !browsable(tag)) return -1;
    snprintf(sql, sizeof(sql), "SELECT %s FROM songs s WHERE s.%s = ?1 ORDER BY " TRACK_ORDER ";",
             g_cols_s, k_tag_col[tag]);
    bd.kind = 1; bd.text = value;
    return visit_sql(h, sql, &bd, visitor, user_data);
}

static int ensure_user_row(hcn_mdb_t *h, const char *uri)
{
    return exec_uri(h, "INSERT OR IGNORE INTO user_song(uri) VALUES(?1);", uri, 0, 0);
}

int hcn_mdb_set_favorite(hcn_mdb_t *h, const char *uri, int on)
{
    if (!h || !uri || !uri[0]) return -1;
    if (ensure_user_row(h, uri) != 0) return -1;
    return exec_uri(h,
        "UPDATE user_song SET favorite = ?2,"
        " fav_time = CASE WHEN ?2 THEN strftime('%s','now') ELSE 0 END WHERE uri = ?1;",
        uri, 1, on ? 1 : 0);
}

int hcn_mdb_is_favorite(hcn_mdb_t *h, const char *uri)
{
    if (!h || !uri) return 0;
    return query_int(h, "SELECT favorite FROM user_song WHERE uri = ?1;", uri, 0) ? 1 : 0;
}

int hcn_mdb_visit_favorites(hcn_mdb_t *h, hcn_mdb_visitor_fn visitor, void *user_data)
{
    char sql[1400];

    if (!h || !visitor) return -1;
    snprintf(sql, sizeof(sql),
             "SELECT %s FROM songs s JOIN user_song u ON u.uri = s.uri"
             " WHERE u.favorite = 1 ORDER BY u.fav_time DESC, s.id;", g_cols_s);
    return visit_sql(h, sql, NULL, visitor, user_data);
}

int hcn_mdb_record_play(hcn_mdb_t *h, const char *uri)
{
    if (!h || !uri || !uri[0]) return -1;
    if (ensure_user_row(h, uri) != 0) return -1;
    return exec_uri(h,
        "UPDATE user_song SET play_count = play_count + 1, last_played = strftime('%s','now'),"
        " play_seq = (SELECT IFNULL(MAX(play_seq), 0) + 1 FROM user_song) WHERE uri = ?1;",
        uri, 0, 0);
}

int hcn_mdb_play_count(hcn_mdb_t *h, const char *uri)
{
    if (!h || !uri) return 0;
    return query_int(h, "SELECT play_count FROM user_song WHERE uri = ?1;", uri, 0);
}

int hcn_mdb_visit_recent(hcn_mdb_t *h, int limit, hcn_mdb_visitor_fn visitor, void *user_data)
{
    char sql[1400];
    bind_t bd;

    if (!h || !visitor || limit <= 0) return -1;
    snprintf(sql, sizeof(sql),
             "SELECT %s FROM songs s JOIN user_song u ON u.uri = s.uri"
             " WHERE u.play_seq > 0 ORDER BY u.play_seq DESC LIMIT ?1 OFFSET ?2;", g_cols_s);
    bd.kind = 2; bd.a = limit; bd.b = 0;
    return visit_sql(h, sql, &bd, visitor, user_data);
}

int hcn_mdb_set_resume(hcn_mdb_t *h, const char *uri, int position_ms)
{
    if (!h || !uri || !uri[0]) return -1;
    if (ensure_user_row(h, uri) != 0) return -1;
    return exec_uri(h, "UPDATE user_song SET resume_ms = ?2 WHERE uri = ?1;", uri, 1, position_ms < 0 ? -1 : position_ms);
}

int hcn_mdb_get_resume(hcn_mdb_t *h, const char *uri)
{
    if (!h || !uri) return -1;
    return query_int(h, "SELECT resume_ms FROM user_song WHERE uri = ?1;", uri, -1);
}

int hcn_mdb_prune_user_data(hcn_mdb_t *h)
{
    if (!h) return -1;
    if (exec(h, "DELETE FROM user_song WHERE uri NOT IN (SELECT uri FROM songs);") != 0) return -1;
    return sqlite3_changes(h->db);
}
