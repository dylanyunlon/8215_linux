#include "hcn_mdb.h"
#include "music_scanner.h"

#include <sqlite3.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <atomic>

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static std::string g_root;

static std::string path(const char *rel) { return g_root + "/" + rel; }

static void mkdirs(const std::string &p)
{
    std::string cur;
    for (size_t i = 0; i < p.size(); i++) {
        cur += p[i];
        if (p[i] == '/' && i > 0) mkdir(cur.c_str(), 0755);
    }
    mkdir(p.c_str(), 0755);
}

static void put_ss(std::vector<unsigned char> &v, uint32_t n)
{
    v.push_back((n >> 21) & 0x7f); v.push_back((n >> 14) & 0x7f);
    v.push_back((n >> 7) & 0x7f);  v.push_back(n & 0x7f);
}

static void frame(std::vector<unsigned char> &v, const char *id, const char *text)
{
    size_t n = strlen(text) + 1;
    v.insert(v.end(), id, id + 4);
    put_ss(v, (uint32_t)n);
    v.push_back(0); v.push_back(0);
    v.push_back(0x03);
    v.insert(v.end(), text, text + n - 1);
}

static void write_mp3(const std::string &p, const char *title, const char *artist, const char *album, const char *track)
{
    std::vector<unsigned char> body;
    if (title) frame(body, "TIT2", title);
    if (artist) frame(body, "TPE1", artist);
    if (album) frame(body, "TALB", album);
    if (track) frame(body, "TRCK", track);
    std::vector<unsigned char> f = {'I', 'D', '3', 4, 0, 0};
    put_ss(f, (uint32_t)body.size());
    f.insert(f.end(), body.begin(), body.end());
    for (int i = 0; i < 2048; i++) f.push_back((unsigned char)(i * 7));
    FILE *fp = fopen(p.c_str(), "wb");
    fwrite(f.data(), 1, f.size(), fp);
    fclose(fp);
}

struct Collect {
    std::vector<std::string> uris, titles, artists;
    std::vector<int> durations;
    int stop_after = -1;
};

static int collect(const hcn_mdb_song_t *s, void *u)
{
    Collect *c = (Collect *)u;
    c->uris.push_back(s->uri ? s->uri : "");
    c->titles.push_back(s->tags[HCN_MDB_TAG_TITLE] ? s->tags[HCN_MDB_TAG_TITLE] : "(null)");
    c->artists.push_back(s->tags[HCN_MDB_TAG_ARTIST] ? s->tags[HCN_MDB_TAG_ARTIST] : "(null)");
    c->durations.push_back(s->duration_ms);
    return (c->stop_after > 0 && (int)c->uris.size() >= c->stop_after) ? 1 : 0;
}

static hcn_mdb_song_t song(const char *uri, const char *title, const char *artist, int dur)
{
    hcn_mdb_song_t s;
    memset(&s, 0, sizeof(s));
    s.uri = uri;
    s.mtime = 1700000000;
    s.duration_ms = dur;
    s.id3_parsed = 1;
    s.tags[HCN_MDB_TAG_TITLE] = title;
    s.tags[HCN_MDB_TAG_ARTIST] = artist;
    s.tags[HCN_MDB_TAG_ALBUM] = "Album";
    return s;
}

static hcn_mdb_song_t g_found;
static std::string g_found_uri;
static int find_cb(const hcn_mdb_song_t *s, void *u)
{
    (void)u;
    g_found = *s;
    g_found_uri = s->uri;
    g_found.uri = g_found_uri.c_str();
    for (int i = 0; i < HCN_MDB_TAG_COUNT; i++) g_found.tags[i] = NULL;
    return 0;
}

static hcn_mdb_song_t song_find_or_die(hcn_mdb_t *h, const char *uri)
{
    memset(&g_found, 0, sizeof(g_found));
    if (hcn_mdb_find(h, uri, find_cb, NULL) != 1) g_found.uri = NULL;
    return g_found;
}

static void test_basic()
{
    std::string db = path("basic.db");
    hcn_mdb_t *h = hcn_mdb_open(db.c_str());
    CHECK(h != NULL);
    CHECK(hcn_mdb_song_count(h) == 0);
    CHECK(hcn_mdb_get_mtime(h) == 0);

    hcn_mdb_song_t a = song("/media/usb0/a/one.mp3", "One 'quoted'\tTab", "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6", 1000);
    hcn_mdb_song_t b = song("/media/usb0/a/two.mp3", "Two", NULL, 2000);
    hcn_mdb_song_t c = song("/media/usb0/ab/three.mp3", "Three", "", 3000);
    hcn_mdb_song_t d = song("/media/usb0/a/sub/four.mp3", "Four", "X", 4000);
    CHECK(hcn_mdb_add_song(h, &a) == 0);
    CHECK(hcn_mdb_add_song(h, &b) == 0);
    CHECK(hcn_mdb_add_song(h, &c) == 0);
    CHECK(hcn_mdb_add_song(h, &d) == 0);
    CHECK(hcn_mdb_song_count(h) == 4);

    hcn_mdb_song_t bad = song(NULL, "x", "y", 0);
    CHECK(hcn_mdb_add_song(h, &bad) == -1);
    bad.uri = "";
    CHECK(hcn_mdb_add_song(h, &bad) == -1);

    CHECK(hcn_mdb_save(h) == 0);
    CHECK(hcn_mdb_get_mtime(h) > 0);
    CHECK(hcn_mdb_save(h) == 0);
    hcn_mdb_close(h);
    CHECK(hcn_mdb_is_db_file(db.c_str()) == 1);

    h = hcn_mdb_open(db.c_str());
    CHECK(h != NULL);
    CHECK(hcn_mdb_song_count(h) == 4);

    Collect all;
    CHECK(hcn_mdb_visit_all(h, collect, &all) == 4);
    CHECK(all.uris.size() == 4 && all.uris[0] == a.uri && all.uris[3] == d.uri);
    CHECK(all.titles[0] == "One 'quoted'\tTab");
    CHECK(all.artists[0] == "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6");
    CHECK(all.artists[1] == "(null)" && all.artists[2] == "(null)");
    CHECK(all.durations[3] == 4000);

    Collect dir;
    CHECK(hcn_mdb_visit_directory(h, "/media/usb0/a/", collect, &dir) == 3);
    CHECK(dir.uris.size() == 3);
    for (auto &u : dir.uris) CHECK(u.find("/ab/") == std::string::npos);

    Collect stop; stop.stop_after = 2;
    CHECK(hcn_mdb_visit_all(h, collect, &stop) == 2);

    Collect p0, p1, p2;
    CHECK(hcn_mdb_visit_page(h, 0, 3, collect, &p0) == 3);
    CHECK(hcn_mdb_visit_page(h, 1, 3, collect, &p1) == 1);
    CHECK(hcn_mdb_visit_page(h, 2, 3, collect, &p2) == 0);
    CHECK(p1.uris.size() == 1 && p1.uris[0] == d.uri);
    CHECK(hcn_mdb_visit_page(h, -1, 3, collect, &p2) == -1);
    CHECK(hcn_mdb_visit_page(h, 0, 0, collect, &p2) == -1);

    hcn_mdb_song_t b2 = song("/media/usb0/a/two.mp3", "Two v2", "New", 2222);
    CHECK(hcn_mdb_add_song(h, &b2) == 0);
    CHECK(hcn_mdb_song_count(h) == 4);
    CHECK(hcn_mdb_remove_song(h, "/media/usb0/ab/three.mp3") == 0);
    CHECK(hcn_mdb_remove_song(h, "/nope.mp3") == -1);
    CHECK(hcn_mdb_song_count(h) == 3);
    hcn_mdb_close(h);

    h = hcn_mdb_open(db.c_str());
    CHECK(hcn_mdb_song_count(h) == 4);
    hcn_mdb_clear(h);
    CHECK(hcn_mdb_song_count(h) == 0);
    hcn_mdb_close(h);
    h = hcn_mdb_open(db.c_str());
    CHECK(hcn_mdb_song_count(h) == 4);
    CHECK(hcn_mdb_add_song(h, &b2) == 0);
    CHECK(hcn_mdb_remove_song(h, "/media/usb0/ab/three.mp3") == 0);
    CHECK(hcn_mdb_save(h) == 0);
    hcn_mdb_close(h);
    h = hcn_mdb_open(db.c_str());
    Collect after;
    CHECK(hcn_mdb_visit_all(h, collect, &after) == 3);
    bool found = false;
    for (size_t i = 0; i < after.uris.size(); i++)
        if (after.uris[i] == b2.uri) { found = true; CHECK(after.titles[i] == "Two v2" && after.durations[i] == 2222); }
    CHECK(found);
    hcn_mdb_close(h);
}

static void test_bad_files()
{
    std::string txt = path("text.db");
    FILE *fp = fopen(txt.c_str(), "w");
    fputs("#uid\ttype\ttitle\n", fp);
    fclose(fp);
    CHECK(hcn_mdb_is_db_file(txt.c_str()) == 0);

    std::string empty = path("empty.db");
    fp = fopen(empty.c_str(), "w"); fclose(fp);
    hcn_mdb_t *h = hcn_mdb_open(empty.c_str());
    CHECK(h != NULL);
    hcn_mdb_close(h);

    std::string fut = path("future.db");
    sqlite3 *raw = NULL;
    sqlite3_open(fut.c_str(), &raw);
    sqlite3_exec(raw, "PRAGMA user_version=99; CREATE TABLE x(y);", NULL, NULL, NULL);
    sqlite3_close(raw);
    CHECK(hcn_mdb_open(fut.c_str()) == NULL);

    CHECK(hcn_mdb_open(NULL) == NULL);
    CHECK(hcn_mdb_open("") == NULL);
    CHECK(hcn_mdb_open("/proc/nonexistent_dir/x.db") == NULL);
    CHECK(hcn_mdb_song_count(NULL) == 0);
    CHECK(hcn_mdb_save(NULL) == -1);
    hcn_mdb_close(NULL);
    hcn_mdb_clear(NULL);
}

static void make_tree()
{
    mkdirs(path("usb/Pop/Jay"));
    mkdirs(path("usb/Rock"));
    mkdirs(path("usb/Hidden"));
    write_mp3(path("usb/Pop/Jay/qinghuaci.mp3"), "\xe9\x9d\x92\xe8\x8a\xb1\xe7\x93\xb7", "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6", "\xe6\x88\x91\xe5\xbe\x88\xe5\xbf\x99", "3");
    write_mp3(path("usb/Pop/Jay/daoxiang.mp3"), "\xe7\xa8\xbb\xe9\xa6\x99", "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6", "\xe9\xad\x94\xe6\x9d\xb0\xe5\xba\xa7", "1");
    write_mp3(path("usb/Rock/song_50%_off.mp3"), "50% Off", "Band_A", "Rock Album", NULL);
    write_mp3(path("usb/Rock/notag.mp3"), NULL, NULL, NULL, NULL);
    write_mp3(path("usb/Hidden/x.mp3"), "Hidden", "H", "H", NULL);
    FILE *fp = fopen(path("usb/Hidden/.nomedia").c_str(), "w"); fclose(fp);
    fp = fopen(path("usb/readme.txt").c_str(), "w"); fputs("x", fp); fclose(fp);
}

static void test_scanner_paths()
{
    make_tree();
    std::string usb = path("usb");

    MusicList *list = music_list_create(16);
    CHECK(music_scan_directory(list, usb.c_str()) == 0);
    CHECK(list->count == 4);

    mkdirs(path("data"));
    std::string txt = path("data/music_0.db");
    FILE *fp = fopen(txt.c_str(), "w");
    fputs("#uid\ttype\ttitle\n1\t0\tOld\tA\tB\t0\t0\t/x.mp3\tx.mp3\td\t1\n", fp);
    fclose(fp);
    CHECK(music_db_save_text(list, path("data/t.txt").c_str()) == -1);
    CHECK(access(path("data/t.txt").c_str(), F_OK) != 0);

    MusicList *l2 = music_list_create(16);
    CHECK(music_db_load(l2, txt.c_str()) == -1);
    CHECK(access(txt.c_str(), F_OK) != 0);
    CHECK(music_db_load_text(l2, txt.c_str()) == -1);

    CHECK(music_db_save(list, txt.c_str()) == 0);
    CHECK(hcn_mdb_is_db_file(txt.c_str()) == 1);

    MusicList *l3 = music_list_create(16);
    CHECK(music_db_load(l3, txt.c_str()) == 4);
    bool saw_jay = false, saw_notag = false;
    for (int i = 0; i < l3->count; i++) {
        if (!strcmp(l3->items[i].title, "\xe9\x9d\x92\xe8\x8a\xb1\xe7\x93\xb7")) {
            saw_jay = true;
            CHECK(!strcmp(l3->items[i].artist, "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6"));
            CHECK(l3->items[i].track_num == 3);
            CHECK(l3->items[i].file_size > 0);
        }
        if (strstr(l3->items[i].filepath, "notag.mp3")) {
            saw_notag = true;
            CHECK(!strcmp(l3->items[i].title, "notag"));
            CHECK(!strcmp(l3->items[i].artist, "Unknown"));
        }
    }
    CHECK(saw_jay && saw_notag);
    for (int i = 0; i < list->count; i++)
        CHECK(!strcmp(list->items[i].filepath, l3->items[i].filepath));

    MusicList *q = music_list_create(4);
    CHECK(music_db_query_by_artist(txt.c_str(), "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6", q) == 2);
    CHECK(music_db_query_by_title(txt.c_str(), "\xe7\xa8\xbb", q) == 1);
    CHECK(music_db_query_by_album(txt.c_str(), "Rock", q) == 1);
    CHECK(music_db_query_by_filepath(txt.c_str(), path("usb/Rock/notag.mp3").c_str(), q) == 1);
    CHECK(music_db_query_by_device(txt.c_str(), path("usb/Pop").c_str(), q) == 2);
    CHECK(music_db_query_by_title(txt.c_str(), "%", q) == 1);
    CHECK(music_db_query_by_artist(txt.c_str(), "Band_A", q) == 1);
    CHECK(music_db_query_by_artist(txt.c_str(), "Band%", q) == 0);
    CHECK(music_db_query_by_device(txt.c_str(), path("usb/Po").c_str(), q) == 0);
    CHECK(music_db_query_by_device(txt.c_str(), (path("usb/Pop") + "/").c_str(), q) == 2);

    music_list_destroy(q);
    music_list_destroy(l3);
    music_list_destroy(l2);
    music_list_destroy(list);
}

static void test_cache_assisted_scan()
{
    std::string db = path("data/music_0.db");
    std::string song = path("usb/Rock/song_50%_off.mp3");
    hcn_mdb_t *h = hcn_mdb_open(db.c_str());
    hcn_mdb_song_t probe = song_find_or_die(h, song.c_str());
    CHECK(probe.uri != NULL);
    hcn_mdb_close(h);

    sqlite3 *raw = NULL;
    sqlite3_open(db.c_str(), &raw);
    sqlite3_exec(raw, "UPDATE songs SET tag_title = 'FROM_CACHE' WHERE uri LIKE '%song_50%';", NULL, NULL, NULL);
    sqlite3_close(raw);

    MusicList *list = music_list_create(16);
    CHECK(music_scan_set_cache(db.c_str()) == 0);
    CHECK(music_scan_directory(list, path("usb").c_str()) == 0);
    CHECK(music_scan_set_cache(NULL) == -1);
    bool cached = false;
    for (int i = 0; i < list->count; i++)
        if (!strcmp(list->items[i].filepath, song.c_str())) cached = !strcmp(list->items[i].title, "FROM_CACHE");
    CHECK(cached);

    struct timespec ts[2];
    ts[0].tv_sec = ts[1].tv_sec = 1600000000; ts[0].tv_nsec = ts[1].tv_nsec = 0;
    CHECK(utimensat(AT_FDCWD, song.c_str(), ts, 0) == 0);
    CHECK(music_scan_set_cache(db.c_str()) == 0);
    volatile int gen = 7;
    CHECK(music_scan_directory_cancellable(list, path("usb").c_str(), &gen, 7, NULL, NULL) >= 0);
    music_scan_set_cache(NULL);
    bool reparsed = false;
    for (int i = 0; i < list->count; i++)
        if (!strcmp(list->items[i].filepath, song.c_str())) reparsed = !strcmp(list->items[i].title, "50% Off");
    CHECK(reparsed);
    CHECK(list->count == 4);

    CHECK(music_scan_set_cache(path("data/none.db").c_str()) == -1);
    CHECK(access(path("data/none.db").c_str(), F_OK) != 0);
    music_list_destroy(list);
}

static void test_scan_direct_and_paging()
{
    std::string db = path("direct.db");
    hcn_mdb_t *h = hcn_mdb_open(db.c_str());
    CHECK(h != NULL);
    int n = music_scan_to_hcn_mdb(h, path("usb").c_str());
    CHECK(n == 4);
    CHECK(hcn_mdb_save(h) == 0);
    CHECK(music_db_get_total_count(h) == 4);

    MusicList *page = music_list_create(MUSIC_PAGE_SIZE);
    CHECK(music_db_load_page(h, 0, 3, page) == 3);
    CHECK(page->count == 3);
    CHECK(music_db_load_page(h, 1, 3, page) == 1);
    CHECK(page->count == 1);
    CHECK(music_db_load_page(h, 2, 3, page) == 0);
    music_list_destroy(page);

    volatile int cancel = 0;
    hcn_mdb_clear(h);
    n = music_scan_to_hcn_mdb_cancellable(h, path("usb").c_str(), &cancel, 0, NULL, NULL);
    CHECK(n == 4);
    cancel = 1;
    hcn_mdb_clear(h);
    n = music_scan_to_hcn_mdb_cancellable(h, path("usb").c_str(), &cancel, 0, NULL, NULL);
    printf("  cancelled scan returned %d\n", n);
    hcn_mdb_close(h);
}

static void test_bulk()
{
    std::string db = path("bulk.db");
    hcn_mdb_t *h = hcn_mdb_open(db.c_str());
    char uri[128], title[64];
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < 10000; i++) {
        snprintf(uri, sizeof(uri), "/media/usb0/d%03d/song%05d.mp3", i / 100, i);
        snprintf(title, sizeof(title), "Song %d", i);
        hcn_mdb_song_t s = song(uri, title, "A", i);
        if (hcn_mdb_add_song(h, &s) != 0) { CHECK(0); break; }
    }
    CHECK(hcn_mdb_save(h) == 0);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double ms = (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
    CHECK(hcn_mdb_song_count(h) == 10000);
    Collect p;
    CHECK(hcn_mdb_visit_page(h, 499, 20, collect, &p) == 20);
    CHECK(p.uris.back() == "/media/usb0/d099/song09999.mp3");
    Collect d;
    CHECK(hcn_mdb_visit_directory(h, "/media/usb0/d042", collect, &d) == 100);
    hcn_mdb_close(h);
    struct stat st;
    stat(db.c_str(), &st);
    printf("  10000 songs: insert+commit %.0f ms (host), file %ld KB\n", ms, (long)st.st_size / 1024);
}

static void test_migration_and_recovery()
{
    std::string v1 = path("v1.db");
    sqlite3 *raw = NULL;
    sqlite3_open(v1.c_str(), &raw);
    sqlite3_exec(raw,
        "CREATE TABLE songs (id INTEGER PRIMARY KEY AUTOINCREMENT, uri TEXT NOT NULL UNIQUE,"
        " dir_path TEXT NOT NULL DEFAULT '', filename TEXT NOT NULL DEFAULT '', mtime INTEGER DEFAULT 0,"
        " added INTEGER DEFAULT 0, duration_ms INTEGER DEFAULT -1, id3_parsed INTEGER DEFAULT 0,"
        " tag_artist TEXT DEFAULT '', tag_album TEXT DEFAULT '', tag_title TEXT DEFAULT '', tag_track TEXT DEFAULT '',"
        " tag_genre TEXT DEFAULT '', tag_date TEXT DEFAULT '', tag_composer TEXT DEFAULT '', tag_disc TEXT DEFAULT '',"
        " tag_comment TEXT DEFAULT '', tag_album_artist TEXT DEFAULT '');"
        "CREATE TABLE meta (key TEXT PRIMARY KEY, value INTEGER);"
        "INSERT INTO songs(uri, tag_title, tag_artist) VALUES('/m/a.mp3', 'Kept', 'Art');"
        "PRAGMA user_version=1;", NULL, NULL, NULL);
    sqlite3_close(raw);

    hcn_mdb_t *h = hcn_mdb_open(v1.c_str());
    CHECK(h != NULL);
    CHECK(hcn_mdb_open_flags(h) == 0);
    CHECK(hcn_mdb_song_count(h) == 1);
    Collect c;
    CHECK(hcn_mdb_visit_all(h, collect, &c) == 1 && c.titles[0] == "Kept");
    CHECK(hcn_mdb_set_favorite(h, "/m/a.mp3", 1) == 0);
    CHECK(hcn_mdb_is_favorite(h, "/m/a.mp3") == 1);
    hcn_mdb_close(h);
    sqlite3_open(v1.c_str(), &raw);
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(raw, "PRAGMA user_version;", -1, &st, NULL);
    sqlite3_step(st);
    CHECK(sqlite3_column_int(st, 0) == 2);
    sqlite3_finalize(st);
    sqlite3_close(raw);

    std::string txt = path("was_text.db");
    FILE *fp = fopen(txt.c_str(), "w");
    fputs("#uid\ttype\ttitle\n", fp);
    fclose(fp);
    h = hcn_mdb_open(txt.c_str());
    CHECK(h != NULL);
    CHECK(hcn_mdb_open_flags(h) & HCN_MDB_OPEN_RECOVERED);
    CHECK(hcn_mdb_song_count(h) == 0);
    hcn_mdb_close(h);
    CHECK(hcn_mdb_is_db_file(txt.c_str()) == 1);
    CHECK(access((txt + ".bad").c_str(), F_OK) == 0);

    std::string bad = path("corrupt.db");
    h = hcn_mdb_open(bad.c_str());
    char uri[64];
    for (int i = 0; i < 300; i++) {
        snprintf(uri, sizeof(uri), "/m/%03d.mp3", i);
        hcn_mdb_song_t s = song(uri, "T", "A", i);
        hcn_mdb_add_song(h, &s);
    }
    hcn_mdb_save(h);
    hcn_mdb_close(h);
    sqlite3_open(bad.c_str(), &raw);
    sqlite3_exec(raw, "PRAGMA wal_checkpoint(TRUNCATE); PRAGMA journal_mode=DELETE;", NULL, NULL, NULL);
    sqlite3_close(raw);
    int fd = open(bad.c_str(), O_WRONLY);
    char junk[4096];
    memset(junk, 0x5a, sizeof(junk));
    CHECK(pwrite(fd, junk, sizeof(junk), 4096) == (ssize_t)sizeof(junk));
    CHECK(pwrite(fd, junk, sizeof(junk), 8192) == (ssize_t)sizeof(junk));
    close(fd);
    h = hcn_mdb_open(bad.c_str());
    CHECK(h != NULL);
    CHECK(hcn_mdb_open_flags(h) & HCN_MDB_OPEN_RECOVERED);
    CHECK(hcn_mdb_song_count(h) == 0);
    hcn_mdb_close(h);
    CHECK(access((bad + ".bad").c_str(), F_OK) == 0);
}

struct Values { std::vector<std::string> v; std::vector<int> n; };
static int value_cb(const char *value, int count, void *u)
{
    Values *x = (Values *)u;
    x->v.push_back(value);
    x->n.push_back(count);
    return 0;
}

static void test_browse_and_user_data()
{
    std::string db = path("lib.db");
    hcn_mdb_t *h = hcn_mdb_open(db.c_str());
    struct { const char *uri, *title, *artist, *album, *track, *disc, *artist_sort, *album_sort; } rows[] = {
        {"/u/1.mp3", "Z Song", "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6", "Ye Hui Mei", "2", "1", "zhou jie lun", "ye hui mei"},
        {"/u/2.mp3", "A Song", "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6", "Ye Hui Mei", "1", "1", "zhou jie lun", "ye hui mei"},
        {"/u/3.mp3", "B Song", "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6", "Fan Te Xi", "10", "1", "zhou jie lun", "fan te xi"},
        {"/u/4.mp3", "C Song", "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6", "Fan Te Xi", "9", "1", "zhou jie lun", "fan te xi"},
        {"/u/5.mp3", "D Song", "Adele", "25", "1", "2", "", ""},
        {"/u/6.mp3", "E Song", "Adele", "25", "1", "1", "", ""},
        {"/u/7.mp3", "F Song", "", "", "", "", "", ""},
    };
    for (auto &r : rows) {
        hcn_mdb_song_t s = song(r.uri, r.title, r.artist[0] ? r.artist : NULL, 1000);
        s.tags[HCN_MDB_TAG_ALBUM] = r.album[0] ? r.album : NULL;
        s.tags[HCN_MDB_TAG_TRACK] = r.track;
        s.tags[HCN_MDB_TAG_DISC] = r.disc;
        s.tags[HCN_MDB_TAG_ARTIST_SORT] = r.artist_sort;
        s.tags[HCN_MDB_TAG_ALBUM_SORT] = r.album_sort;
        s.file_size = 12345;
        CHECK(hcn_mdb_add_song(h, &s) == 0);
    }
    CHECK(hcn_mdb_save(h) == 0);

    Values artists;
    CHECK(hcn_mdb_visit_tag_values(h, HCN_MDB_TAG_ARTIST, value_cb, &artists) == 2);
    CHECK(artists.v.size() == 2 && artists.v[0] == "Adele" && artists.n[0] == 2);
    CHECK(artists.v[1] == "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6" && artists.n[1] == 4);
    Values albums;
    CHECK(hcn_mdb_visit_tag_values(h, HCN_MDB_TAG_ALBUM, value_cb, &albums) == 3);
    CHECK(albums.v[0] == "25" && albums.v[1] == "Fan Te Xi" && albums.v[2] == "Ye Hui Mei");
    CHECK(hcn_mdb_visit_tag_values(h, HCN_MDB_TAG_TITLE, value_cb, &albums) == -1);

    Collect jay;
    CHECK(hcn_mdb_visit_by_tag(h, HCN_MDB_TAG_ARTIST, "\xe5\x91\xa8\xe6\x9d\xb0\xe4\xbc\xa6", collect, &jay) == 4);
    CHECK(jay.uris.size() == 4 && jay.uris[0] == "/u/4.mp3" && jay.uris[1] == "/u/3.mp3" &&
          jay.uris[2] == "/u/2.mp3" && jay.uris[3] == "/u/1.mp3");
    Collect adele;
    CHECK(hcn_mdb_visit_by_tag(h, HCN_MDB_TAG_ALBUM, "25", collect, &adele) == 2);
    CHECK(adele.uris[0] == "/u/6.mp3" && adele.uris[1] == "/u/5.mp3");

    hcn_mdb_song_t f = song_find_or_die(h, "/u/5.mp3");
    CHECK(f.uri != NULL && f.file_size == 12345 && f.duration_ms == 1000);
    CHECK(song_find_or_die(h, "/nope").uri == NULL);

    CHECK(hcn_mdb_set_favorite(h, "/u/2.mp3", 1) == 0);
    CHECK(hcn_mdb_set_favorite(h, "/u/5.mp3", 1) == 0);
    CHECK(hcn_mdb_set_favorite(h, "/u/5.mp3", 0) == 0);
    CHECK(hcn_mdb_is_favorite(h, "/u/2.mp3") == 1);
    CHECK(hcn_mdb_is_favorite(h, "/u/5.mp3") == 0);
    CHECK(hcn_mdb_is_favorite(h, "/u/9.mp3") == 0);
    Collect favs;
    CHECK(hcn_mdb_visit_favorites(h, collect, &favs) == 1 && favs.uris[0] == "/u/2.mp3");

    CHECK(hcn_mdb_record_play(h, "/u/1.mp3") == 0);
    CHECK(hcn_mdb_record_play(h, "/u/3.mp3") == 0);
    CHECK(hcn_mdb_record_play(h, "/u/1.mp3") == 0);
    CHECK(hcn_mdb_play_count(h, "/u/1.mp3") == 2);
    CHECK(hcn_mdb_play_count(h, "/u/3.mp3") == 1);
    CHECK(hcn_mdb_play_count(h, "/u/4.mp3") == 0);
    Collect recent;
    CHECK(hcn_mdb_visit_recent(h, 10, collect, &recent) == 2);
    CHECK(recent.uris[0] == "/u/1.mp3" && recent.uris[1] == "/u/3.mp3");
    Collect recent1;
    CHECK(hcn_mdb_visit_recent(h, 1, collect, &recent1) == 1);

    CHECK(hcn_mdb_get_resume(h, "/u/4.mp3") == -1);
    CHECK(hcn_mdb_set_resume(h, "/u/4.mp3", 83500) == 0);
    CHECK(hcn_mdb_get_resume(h, "/u/4.mp3") == 83500);
    hcn_mdb_close(h);

    h = hcn_mdb_open(db.c_str());
    hcn_mdb_clear(h);
    for (auto &r : rows) {
        if (!strcmp(r.uri, "/u/1.mp3")) continue;
        hcn_mdb_song_t s = song(r.uri, r.title, r.artist, 1000);
        CHECK(hcn_mdb_add_song(h, &s) == 0);
    }
    CHECK(hcn_mdb_prune_user_data(h) == 1);
    CHECK(hcn_mdb_save(h) == 0);
    hcn_mdb_close(h);
    h = hcn_mdb_open(db.c_str());
    CHECK(hcn_mdb_is_favorite(h, "/u/2.mp3") == 1);
    CHECK(hcn_mdb_get_resume(h, "/u/4.mp3") == 83500);
    CHECK(hcn_mdb_play_count(h, "/u/3.mp3") == 1);
    CHECK(hcn_mdb_play_count(h, "/u/1.mp3") == 0);
    Collect recent2;
    CHECK(hcn_mdb_visit_recent(h, 10, collect, &recent2) == 1 && recent2.uris[0] == "/u/3.mp3");
    hcn_mdb_close(h);

    std::string scanned = path("data/music_0.db");
    MusicList *l = music_list_create(8);
    h = hcn_mdb_open(scanned.c_str());
    std::string jay_song = path("usb/Pop/Jay/daoxiang.mp3");
    CHECK(hcn_mdb_set_favorite(h, jay_song.c_str(), 1) == 0);
    CHECK(hcn_mdb_set_favorite(h, "/gone.mp3", 1) == 0);
    hcn_mdb_close(h);
    CHECK(music_db_load(l, scanned.c_str()) == 4);
    CHECK(music_db_save(l, scanned.c_str()) == 0);
    h = hcn_mdb_open(scanned.c_str());
    CHECK(hcn_mdb_is_favorite(h, jay_song.c_str()) == 1);
    CHECK(hcn_mdb_is_favorite(h, "/gone.mp3") == 0);
    hcn_mdb_close(h);
    music_list_destroy(l);
}

struct ConcCtx { std::string db; std::atomic<int> done{0}; std::atomic<int> reads{0}; std::atomic<int> read_fail{0}; std::atomic<int> write_fail{0}; };

static void *writer(void *arg)
{
    ConcCtx *c = (ConcCtx *)arg;
    char uri[128];
    for (int round = 0; round < 5; round++) {
        hcn_mdb_t *h = hcn_mdb_open(c->db.c_str());
        if (!h) { c->write_fail++; continue; }
        hcn_mdb_clear(h);
        for (int i = 0; i < 2000; i++) {
            snprintf(uri, sizeof(uri), "/media/usb0/r%d/s%04d.mp3", round, i);
            hcn_mdb_song_t s = song(uri, "T", i % 2 ? "Even" : "Odd", i);
            if (hcn_mdb_add_song(h, &s) != 0) { c->write_fail++; break; }
        }
        if (hcn_mdb_save(h) != 0) c->write_fail++;
        hcn_mdb_close(h);
    }
    c->done = 1;
    return NULL;
}

static void *reader(void *arg)
{
    ConcCtx *c = (ConcCtx *)arg;
    MusicList *q = music_list_create(16);
    while (!c->done) {
        int n = music_db_query_by_artist(c->db.c_str(), "Odd", q);
        if (n < 0 || (n != 0 && n != 1000)) { if (c->read_fail < 5) fprintf(stderr, "  read got %d\n", n); c->read_fail++; }
        c->reads++;
    }
    music_list_destroy(q);
    return NULL;
}

static void test_concurrent()
{
    ConcCtx c;
    c.db = path("conc.db");
    hcn_mdb_t *h = hcn_mdb_open(c.db.c_str());
    hcn_mdb_close(h);
    pthread_t w, r;
    pthread_create(&r, NULL, reader, &c);
    pthread_create(&w, NULL, writer, &c);
    pthread_join(w, NULL);
    pthread_join(r, NULL);
    printf("  concurrent: %d reads during 5 write rounds, read_fail=%d write_fail=%d\n",
           c.reads.load(), c.read_fail.load(), c.write_fail.load());
    CHECK(c.reads > 0);
    CHECK(c.read_fail == 0);
    CHECK(c.write_fail == 0);
}

int main()
{
    char tmpl[] = "/tmp/hcn_mdb_test_XXXXXX";
    g_root = mkdtemp(tmpl);
    printf("sqlite %s, root %s\n", sqlite3_libversion(), g_root.c_str());

    test_basic();
    test_bad_files();
    test_migration_and_recovery();
    test_scanner_paths();
    test_cache_assisted_scan();
    test_browse_and_user_data();
    test_scan_direct_and_paging();
    test_bulk();
    test_concurrent();

    printf("%s: %d passed, %d failed\n", g_fail ? "FAIL" : "PASS", g_pass, g_fail);
    std::string cmd = "rm -rf " + g_root;
    if (!g_fail && system(cmd.c_str()) != 0) return 1;
    return g_fail ? 1 : 0;
}
