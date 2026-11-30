#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "hcn_music_mw.h"
#include "fake_usb.h"
#include "music_app.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MNT "/tmp/hcn_stack/usb1"
#define MNT2 "/tmp/hcn_stack/usb2"

typedef struct {
    hcn_music_mw_event_t ev;
    int32_t arg;
    pthread_t tid;
} rec_t;

static rec_t g_rec[512];
static int g_nrec;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static hcn_music_mw_t *H;
static int g_fail, g_checks, g_skip;
static int g_manual;
static pthread_t g_pump;
static int g_pump_run;

static void *pump_loop(void *arg)
{
    (void)arg;
    while (__atomic_load_n(&g_pump_run, __ATOMIC_ACQUIRE)) {
        hcn_music_mw_poll(H);
        usleep(5000);
    }
    return NULL;
}

#define GROUP_PLAY_WORKS 1

#define SKIP(why) do { g_skip++; printf("SKIP %s:%d  %s\n", __FILE__, __LINE__, why); } while (0)
#define KNOWN_BUG "music_app_play_folder/play_group are no-ops (MusicList C/C++ layout bug)"
#define KNOWN_BUG_CUE "CUE tracks are dropped (MusicList C/C++ layout bug in hcn_tag_bridge)"

#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static void on_event(hcn_music_mw_event_t ev, int32_t arg, void *user)
{
    (void)user;
    pthread_mutex_lock(&g_mu);
    if (g_nrec < 512) {
        g_rec[g_nrec].ev = ev;
        g_rec[g_nrec].arg = arg;
        g_rec[g_nrec].tid = pthread_self();
        g_nrec++;
    }
    pthread_mutex_unlock(&g_mu);
}

static int mark(void)
{
    int n;
    pthread_mutex_lock(&g_mu);
    n = g_nrec;
    pthread_mutex_unlock(&g_mu);
    return n;
}

static int wait_event(hcn_music_mw_event_t ev, int from, int ms)
{
    int waited = 0, i;
    while (waited <= ms) {
        pthread_mutex_lock(&g_mu);
        for (i = from; i < g_nrec; i++)
            if (g_rec[i].ev == ev) {
                pthread_mutex_unlock(&g_mu);
                return i;
            }
        pthread_mutex_unlock(&g_mu);
        usleep(10000);
        waited += 10;
    }
    return -1;
}

static int track_is(const char *title)
{
    hcn_music_mw_status_t st;
    st.size = sizeof(st);
    return hcn_music_mw_get_status(H, &st) == 0 && strcmp(st.track.title, title) == 0;
}

static int wait_track(const char *title, int ms)
{
    int waited = 0;
    while (waited <= ms) {
        if (track_is(title))
            return 1;
        usleep(10000);
        waited += 10;
    }
    return 0;
}

static int wait_folder(const char *needle, int ms)
{
    hcn_music_mw_status_t st;
    int waited = 0;
    while (waited <= ms) {
        st.size = sizeof(st);
        if (hcn_music_mw_get_status(H, &st) == 0 && strstr(st.track.folder, needle) != NULL)
            return 1;
        usleep(10000);
        waited += 10;
    }
    return 0;
}

static int status_count(void)
{
    hcn_music_mw_status_t st;
    st.size = sizeof(st);
    return hcn_music_mw_get_status(H, &st) == 0 ? st.count : -99;
}

static int wait_count(int n, int ms)
{
    int waited = 0;
    while (waited <= ms) {
        if (status_count() == n)
            return 1;
        usleep(10000);
        waited += 10;
    }
    return 0;
}

static hcn_music_mw_query_t *open_q(hcn_music_mw_scope_t s, const char *key)
{
    hcn_music_mw_query_t *q = NULL;
    int rc = hcn_music_mw_query_open(H, s, key, HCN_MUSIC_MW_DEVICE_ANY, 0, &q);
    return rc == 0 ? q : NULL;
}

static int index_of_title(hcn_music_mw_query_t *q, const char *title)
{
    int n = hcn_music_mw_query_count(q), i;
    hcn_music_mw_track_t t;
    for (i = 0; i < n; i++)
        if (hcn_music_mw_query_get(q, i, &t) == 0 && strcmp(t.title, title) == 0)
            return i;
    return -1;
}

static void path_of(const char *title, char *out, size_t cap)
{
    hcn_music_mw_query_t *q = open_q(HCN_MUSIC_MW_SCOPE_ALL, NULL);
    hcn_music_mw_track_t t;
    int i = q ? index_of_title(q, title) : -1;
    out[0] = '\0';
    if (i >= 0 && hcn_music_mw_query_get(q, i, &t) == 0)
        snprintf(out, cap, "%s", t.path);
    hcn_music_mw_query_close(q);
}

static void play_title_via_search(const char *kw, const char *title)
{
    hcn_music_mw_query_t *q = open_q(HCN_MUSIC_MW_SCOPE_SEARCH, kw);
    CHECK(q != NULL && hcn_music_mw_query_count(q) == 1);
    if (q) {
        CHECK(hcn_music_mw_play_query(H, q, 0) == 0);
        CHECK(wait_track(title, 3000));
    }
    hcn_music_mw_query_close(q);
}

static void test_lifecycle_and_scan(void)
{
    hcn_music_mw_cfg_t cfg;
    hcn_music_mw_device_t dev;
    int err = 0, m;

    memset(&cfg, 0, sizeof(cfg));
    cfg.size = sizeof(cfg);
    cfg.cb = on_event;
    g_manual = getenv("HCN_TEST_MANUAL") && atoi(getenv("HCN_TEST_MANUAL"));
    cfg.flags = g_manual ? HCN_MUSIC_MW_CFG_MANUAL_POLL : 0;
    H = hcn_music_mw_open(&cfg, &err);
    CHECK(H != NULL && err == 0);
    if (H && g_manual) {
        __atomic_store_n(&g_pump_run, 1, __ATOMIC_RELEASE);
        pthread_create(&g_pump, NULL, pump_loop, NULL);
    }
    CHECK(!H || hcn_music_mw_poll(H) == (g_manual ? 0 : HCN_MUSIC_MW_ESTATE));
    CHECK(hcn_music_mw_device_count(H) == 0);

    m = mark();
    fake_usb_plug(MNT);
    CHECK(wait_event(HCN_MUSIC_MW_EV_DEVICE_ADDED, m, 5000) >= 0);
    CHECK(wait_event(HCN_MUSIC_MW_EV_SCAN_STARTED, m, 5000) >= 0);
    CHECK(wait_event(HCN_MUSIC_MW_EV_SCAN_DONE, m, 20000) >= 0);
    CHECK(hcn_music_mw_device_count(H) == 1);
    dev.size = sizeof(dev);
    CHECK(hcn_music_mw_device_get(H, 0, &dev) == 0);
    CHECK(dev.state == HCN_MUSIC_MW_DEV_READY);
    CHECK(dev.track_count == 5);
    CHECK(strcmp(dev.mount_point, MNT) == 0);
    CHECK(wait_count(5, 3000));
}

static void test_all_and_ranges(void)
{
    hcn_music_mw_query_t *q = open_q(HCN_MUSIC_MW_SCOPE_ALL, NULL);
    hcn_music_mw_track_t t[8];
    const char *want[] = {"Song1", "Song2", "Song3", "Song4", "Rootsong"};
    int i, seen = 0;

    CHECK(q != NULL);
    CHECK(hcn_music_mw_query_count(q) == 5);
    for (i = 0; i < 5; i++) {
        int k;
        CHECK(hcn_music_mw_query_get(q, i, &t[0]) == 0);
        CHECK(t[0].size == sizeof(t[0]) && t[0].path[0] == '/' && t[0].file_size > 0);
        for (k = 0; k < 5; k++)
            if (strcmp(t[0].title, want[k]) == 0)
                seen |= 1 << k;
    }
    CHECK(seen == 31);
    CHECK(hcn_music_mw_query_range(q, 0, 8, t) == 5);
    CHECK(hcn_music_mw_query_range(q, 3, 8, t) == 2);
    CHECK(hcn_music_mw_query_range(q, 5, 8, t) == 0);
    CHECK(hcn_music_mw_query_range(q, 1, 2, t) == 2);
    CHECK(hcn_music_mw_query_get(q, 5, &t[0]) == HCN_MUSIC_MW_ENOENT);
    CHECK(hcn_music_mw_query_get(q, -1, &t[0]) == HCN_MUSIC_MW_ENOENT);
    CHECK(hcn_music_mw_query_range(q, -1, 2, t) == HCN_MUSIC_MW_EINVAL);
    hcn_music_mw_query_close(q);

    q = open_q(HCN_MUSIC_MW_SCOPE_ALL, NULL);
    i = index_of_title(q, "Song1");
    CHECK(i >= 0 && hcn_music_mw_query_get(q, i, &t[0]) == 0);
    CHECK(strcmp(t[0].artist, "ArtistA") == 0 && strcmp(t[0].album, "AlbumX") == 0 && t[0].track_no == 1);
    CHECK(strstr(t[0].folder, "AlbumX") != NULL);
    hcn_music_mw_query_close(q);
}

static void test_groups_cross_checked(void)
{
    hcn_music_mw_group_t g[16];
    hcn_music_mw_query_t *q;
    int n, i, total, kinds[3] = {HCN_MUSIC_MW_GROUP_FOLDER, HCN_MUSIC_MW_GROUP_ALBUM, HCN_MUSIC_MW_GROUP_ARTIST};
    hcn_music_mw_scope_t scopes[3] = {HCN_MUSIC_MW_SCOPE_FOLDER, HCN_MUSIC_MW_SCOPE_ALBUM, HCN_MUSIC_MW_SCOPE_ARTIST};
    int k;

    for (k = 0; k < 3; k++) {
        n = hcn_music_mw_group_count(H, (hcn_music_mw_group_kind_t)kinds[k], HCN_MUSIC_MW_DEVICE_ANY);
        CHECK(n > 0);
        CHECK(hcn_music_mw_group_range(H, (hcn_music_mw_group_kind_t)kinds[k], HCN_MUSIC_MW_DEVICE_ANY, 0, 16, g) == n);
        total = 0;
        for (i = 0; i < n; i++) {
            q = open_q(scopes[k], g[i].name);
            CHECK(q != NULL);
            CHECK(q && hcn_music_mw_query_count(q) == g[i].track_count);
            total += g[i].track_count;
            hcn_music_mw_query_close(q);
        }
        if (k == 0)
            CHECK(total == 5);
        else
            CHECK(total == 5);
    }

    n = hcn_music_mw_group_count(H, HCN_MUSIC_MW_GROUP_ALBUM, HCN_MUSIC_MW_DEVICE_ANY);
    CHECK(n == 4);
    hcn_music_mw_group_range(H, HCN_MUSIC_MW_GROUP_ALBUM, HCN_MUSIC_MW_DEVICE_ANY, 0, 16, g);
    for (i = 0; i < n; i++)
        if (strcmp(g[i].name, "AlbumX") == 0)
            CHECK(g[i].track_count == 2);
    n = hcn_music_mw_group_count(H, HCN_MUSIC_MW_GROUP_ARTIST, HCN_MUSIC_MW_DEVICE_ANY);
    CHECK(n == 3);
    hcn_music_mw_group_range(H, HCN_MUSIC_MW_GROUP_ARTIST, HCN_MUSIC_MW_DEVICE_ANY, 0, 16, g);
    for (i = 0; i < n; i++)
        if (strcmp(g[i].name, "ArtistA") == 0)
            CHECK(g[i].track_count == 3);
    CHECK(hcn_music_mw_group_range(H, HCN_MUSIC_MW_GROUP_ARTIST, HCN_MUSIC_MW_DEVICE_ANY, 1, 1, g) == 1);
    CHECK(hcn_music_mw_group_range(H, HCN_MUSIC_MW_GROUP_ARTIST, HCN_MUSIC_MW_DEVICE_ANY, 9, 5, g) == 0);

    q = open_q(HCN_MUSIC_MW_SCOPE_FOLDER, MNT "/Rock");
    CHECK(q != NULL && hcn_music_mw_query_count(q) == 0);
    hcn_music_mw_query_close(q);
    q = open_q(HCN_MUSIC_MW_SCOPE_FOLDER, MNT "/Rock/ArtistA - AlbumX");
    CHECK(q != NULL && hcn_music_mw_query_count(q) == 2);
    hcn_music_mw_query_close(q);
    q = open_q(HCN_MUSIC_MW_SCOPE_ALBUM, "NoSuchAlbum");
    CHECK(q == NULL);
}

static void test_search(void)
{
    struct { const char *kw; int n; } cases[] = {
        {"song1", 1}, {"SONG1", 1}, {"artistb", 1}, {"albumx", 2}, {"song", 5}, {"zzz", 0}};
    size_t i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        hcn_music_mw_query_t *q = open_q(HCN_MUSIC_MW_SCOPE_SEARCH, cases[i].kw);
        CHECK(q != NULL && hcn_music_mw_query_count(q) == cases[i].n);
        hcn_music_mw_query_close(q);
    }
    CHECK(open_q(HCN_MUSIC_MW_SCOPE_SEARCH, "") == NULL);
    CHECK(open_q(HCN_MUSIC_MW_SCOPE_SEARCH, NULL) == NULL);
}

static void test_play_and_favorites(void)
{
    hcn_music_mw_query_t *q = open_q(HCN_MUSIC_MW_SCOPE_ALL, NULL), *f;
    hcn_music_mw_track_t t;
    hcn_music_mw_status_t st;
    char p1[512], p3[512];
    pthread_t self = pthread_self();
    int m, ev, i;

    m = mark();
    i = index_of_title(q, "Song2");
    CHECK(i >= 0 && hcn_music_mw_play_query(H, q, i) == 0);
    CHECK(wait_track("Song2", 3000));
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && st.state == HCN_MUSIC_MW_ST_PLAYING && st.index == i && st.count == 5);
    ev = wait_event(HCN_MUSIC_MW_EV_TRACK, m, 2000);
    CHECK(ev >= 0 && !pthread_equal(g_rec[ev].tid, self));
    CHECK(hcn_music_mw_query_get(q, i, &t) == 0 && st.track.uid == t.uid);
    CHECK(hcn_music_mw_play_query(H, q, 99) == HCN_MUSIC_MW_EINVAL);
    hcn_music_mw_query_close(q);

    path_of("Song1", p1, sizeof(p1));
    path_of("Song3", p3, sizeof(p3));
    CHECK(p1[0] && p3[0]);
    CHECK(hcn_music_mw_favorite_get(H, p1) == 0);
    f = open_q(HCN_MUSIC_MW_SCOPE_FAVORITES, NULL);
    CHECK(f != NULL && hcn_music_mw_query_count(f) == 0);
    hcn_music_mw_query_close(f);

    m = mark();
    CHECK(hcn_music_mw_favorite_set(H, p1, 1) == 0);
    CHECK(hcn_music_mw_favorite_set(H, p1, 1) == 0);
    CHECK(hcn_music_mw_favorite_set(H, p3, 1) == 0);
    CHECK(hcn_music_mw_favorite_get(H, p1) == 1 && hcn_music_mw_favorite_get(H, p3) == 1);
    CHECK(hcn_music_mw_favorite_set(H, "/nope/x.mp3", 1) == HCN_MUSIC_MW_ENOENT);
    ev = wait_event(HCN_MUSIC_MW_EV_FAVORITE, m, 2000);
    CHECK(ev >= 0 && g_rec[ev].arg == 1 && !pthread_equal(g_rec[ev].tid, self));

    f = open_q(HCN_MUSIC_MW_SCOPE_FAVORITES, NULL);
    CHECK(f != NULL && hcn_music_mw_query_count(f) == 2);
    CHECK(f && hcn_music_mw_query_get(f, 0, &t) == 0 && (t.flags & HCN_MUSIC_MW_TRK_FAVORITE));
    i = f ? index_of_title(f, "Song3") : -1;
    CHECK(i >= 0 && hcn_music_mw_play_query(H, f, i) == 0);
    CHECK(wait_track("Song3", 3000));
    CHECK(wait_count(5, 2000));
    hcn_music_mw_query_close(f);

    m = mark();
    CHECK(hcn_music_mw_favorite_set(H, p3, 0) == 0);
    CHECK(hcn_music_mw_favorite_set(H, p3, 0) == 0);
    ev = wait_event(HCN_MUSIC_MW_EV_FAVORITE, m, 2000);
    CHECK(ev >= 0 && g_rec[ev].arg == 0);
    CHECK(hcn_music_mw_favorite_get(H, p3) == 0 && hcn_music_mw_favorite_get(H, p1) == 1);
    f = open_q(HCN_MUSIC_MW_SCOPE_FAVORITES, NULL);
    CHECK(f != NULL && hcn_music_mw_query_count(f) == 1);
    hcn_music_mw_query_close(f);
    CHECK(hcn_music_mw_favorite_set(H, p1, 0) == 0);
    CHECK(hcn_music_mw_favorite_get(H, "") == HCN_MUSIC_MW_EINVAL);
}

static void test_folder_group_search_queue_play(void)
{
    hcn_music_mw_query_t *q, *qq;
    hcn_music_mw_track_t t;
    hcn_music_mw_status_t st;

    q = open_q(HCN_MUSIC_MW_SCOPE_FOLDER, MNT "/Rock/ArtistA - AlbumX");
    CHECK(q != NULL);
    CHECK(hcn_music_mw_play_query(H, q, 1) == HCN_MUSIC_MW_ENOTSUP);
    if (GROUP_PLAY_WORKS) {
        CHECK(hcn_music_mw_play_query(H, q, 0) == 0);
        CHECK(wait_count(2, 3000));
        CHECK(wait_folder("AlbumX", 3000));
        qq = open_q(HCN_MUSIC_MW_SCOPE_QUEUE, NULL);
        CHECK(qq != NULL && hcn_music_mw_query_count(qq) == 2);
        CHECK(hcn_music_mw_query_get(qq, 0, &t) == 0 && strstr(t.path, "AlbumX") != NULL);
        CHECK(hcn_music_mw_query_get(qq, 1, &t) == 0 && strstr(t.path, "AlbumX") != NULL);
        CHECK(hcn_music_mw_query_get(qq, 2, &t) == HCN_MUSIC_MW_ENOENT);
        hcn_music_mw_query_close(qq);
    } else {
        SKIP(KNOWN_BUG);
    }
    hcn_music_mw_query_close(q);

    CHECK(hcn_music_mw_queue_restore(H) == 0);
    CHECK(wait_count(5, 3000));

    q = open_q(HCN_MUSIC_MW_SCOPE_ALBUM, "AlbumZ");
    CHECK(q != NULL && hcn_music_mw_query_count(q) == 1);
    if (GROUP_PLAY_WORKS) {
        CHECK(hcn_music_mw_play_query(H, q, 0) == 0);
        CHECK(wait_track("Song4", 3000));
        CHECK(wait_count(1, 3000));
    } else {
        SKIP(KNOWN_BUG);
    }
    hcn_music_mw_query_close(q);

    q = open_q(HCN_MUSIC_MW_SCOPE_ARTIST, "ArtistA");
    CHECK(q != NULL && hcn_music_mw_query_count(q) == 3);
    if (GROUP_PLAY_WORKS) {
        CHECK(hcn_music_mw_play_query(H, q, 2) == 0);
        CHECK(wait_count(3, 3000));
        qq = open_q(HCN_MUSIC_MW_SCOPE_QUEUE, NULL);
        CHECK(qq != NULL && hcn_music_mw_query_count(qq) == 3);
        hcn_music_mw_query_close(qq);
    } else {
        SKIP(KNOWN_BUG);
    }
    hcn_music_mw_query_close(q);

    CHECK(hcn_music_mw_queue_restore(H) == 0);
    CHECK(wait_count(5, 3000));
    play_title_via_search("song3", "Song3");
    CHECK(wait_count(5, 3000));

    q = open_q(HCN_MUSIC_MW_SCOPE_ALL, NULL);
    CHECK(q != NULL && hcn_music_mw_set_queue(H, q) == 0);
    hcn_music_mw_query_close(q);
    q = open_q(HCN_MUSIC_MW_SCOPE_ALBUM, "AlbumX");
    CHECK(q != NULL && hcn_music_mw_set_queue(H, q) == HCN_MUSIC_MW_ENOTSUP);
    hcn_music_mw_query_close(q);
    CHECK(open_q(HCN_MUSIC_MW_SCOPE_RECENT, NULL) == NULL);

    qq = open_q(HCN_MUSIC_MW_SCOPE_QUEUE, NULL);
    CHECK(qq != NULL && hcn_music_mw_query_count(qq) == 5);
    CHECK(qq && hcn_music_mw_query_get(qq, 0, &t) == 0);
    hcn_music_mw_query_close(qq);
}

static void test_lyrics_art_tags(void)
{
    hcn_music_mw_lyrics_t *l;
    char p4[512], p1[512], p2[512], p3[512];
    uint8_t *data;
    size_t sz;
    const char *mime, *txt;
    int32_t tm;
    hcn_music_mw_track_t t;
    FILE *f;

    path_of("Song4", p4, sizeof(p4));
    path_of("Song1", p1, sizeof(p1));
    path_of("Song2", p2, sizeof(p2));
    path_of("Song3", p3, sizeof(p3));

    play_title_via_search("song4", "Song4");
    l = hcn_music_mw_lyrics_open(p4);
    CHECK(l != NULL && hcn_music_mw_lyrics_count(l) == 3);
    if (l) {
        CHECK(hcn_music_mw_lyrics_line(l, 1, &tm, &txt) == 0 && tm == 5500 && strcmp(txt, "second line") == 0);
        CHECK(hcn_music_mw_lyrics_line(l, 3, &tm, &txt) == HCN_MUSIC_MW_EINVAL);
        CHECK(hcn_music_mw_lyrics_find(l, 0) == -1);
        CHECK(hcn_music_mw_lyrics_find(l, 1000) == 0);
        CHECK(hcn_music_mw_lyrics_find(l, 5499) == 0);
        CHECK(hcn_music_mw_lyrics_find(l, 5500) == 1);
        CHECK(hcn_music_mw_lyrics_find(l, 7000) == 1);
        CHECK(hcn_music_mw_lyrics_find(l, 99999) == 2);
    }
    hcn_music_mw_lyrics_close(l);
    CHECK(hcn_music_mw_lyrics_open(p1) == NULL);

    play_title_via_search("song1", "Song1");
    CHECK(hcn_music_mw_lyrics_open(p1) == NULL);

    CHECK(hcn_music_mw_get_art(p1, &data, &sz, &mime) == 0 && data && sz > 4);
    CHECK(data && data[0] == 0xFF && data[1] == 0xD8 && mime && strcmp(mime, "image/jpeg") == 0);
    hcn_music_mw_free(data);
    CHECK(hcn_music_mw_get_art(p3, &data, &sz, &mime) == 0 && mime && strcmp(mime, "image/png") == 0);
    hcn_music_mw_free(data);
    CHECK(hcn_music_mw_get_art(p2, &data, &sz, &mime) == HCN_MUSIC_MW_ENOENT && data == NULL && sz == 0 && mime == NULL);
    CHECK(hcn_music_mw_get_art("/no/such.mp3", &data, &sz, NULL) == HCN_MUSIC_MW_ENOENT);
    CHECK(hcn_music_mw_get_art(NULL, &data, &sz, NULL) == HCN_MUSIC_MW_EINVAL);

    CHECK(hcn_music_mw_read_tags(p1, &t) == 0);
    CHECK(strcmp(t.title, "Song1") == 0 && strcmp(t.artist, "ArtistA") == 0 && strcmp(t.album, "AlbumX") == 0);
    CHECK(t.track_no == 1 && (t.flags & HCN_MUSIC_MW_TRK_TAGGED) && strcmp(t.path, p1) == 0 && t.device_id == -1);
    CHECK(hcn_music_mw_read_tags("/no/such.mp3", &t) == HCN_MUSIC_MW_ENOENT);
    f = fopen("/tmp/hcn_stack/notmp3.mp3", "w");
    fputs("not an mp3 at all", f);
    fclose(f);
    CHECK(hcn_music_mw_read_tags("/tmp/hcn_stack/notmp3.mp3", &t) == HCN_MUSIC_MW_EDECODE);
    CHECK(hcn_music_mw_read_tags(NULL, &t) == HCN_MUSIC_MW_EINVAL);
}

static void test_transport(void)
{
    hcn_music_mw_status_t st;
    int m, i;

    play_title_via_search("song2", "Song2");
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && st.duration_ms == 180000);

    CHECK(hcn_music_mw_seek(H, 40000) == 0);
    usleep(150000);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && st.position_ms == 40000);
    CHECK(hcn_music_mw_seek_by(H, 5000) == 0);
    usleep(150000);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && st.position_ms == 45000);
    CHECK(hcn_music_mw_seek_by(H, -3000) == 0);
    usleep(150000);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && st.position_ms == 42000);
    CHECK(hcn_music_mw_seek_by(H, 0) == 0);

    CHECK(hcn_music_mw_pause(H) == 0);
    usleep(150000);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && st.state == HCN_MUSIC_MW_ST_PAUSED);
    CHECK(hcn_music_mw_toggle(H) == 0);
    usleep(150000);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && st.state == HCN_MUSIC_MW_ST_PLAYING);
    CHECK(hcn_music_mw_resume(H) == 0);

    CHECK(hcn_music_mw_set_mode(H, HCN_MUSIC_MW_MODE_LOOP_ALL) == 0);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && st.mode == HCN_MUSIC_MW_MODE_LOOP_ALL);
    CHECK(hcn_music_mw_get_status(H, &st) == 0);
    i = st.index;
    usleep(700000);
    m = mark();
    CHECK(hcn_music_mw_next(H) == 0);
    CHECK(wait_event(HCN_MUSIC_MW_EV_TRACK, m, 3000) >= 0);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && st.index == (i + 1) % 5);
    usleep(700000);
    m = mark();
    CHECK(hcn_music_mw_prev(H) == 0);
    CHECK(wait_event(HCN_MUSIC_MW_EV_TRACK, m, 3000) >= 0);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && st.index == i);

    CHECK(hcn_music_mw_stop(H) == 0);
    usleep(150000);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && st.state == HCN_MUSIC_MW_ST_STOPPED);
}

static void *status_hammer(void *arg)
{
    volatile int *stop = (volatile int *)arg;
    hcn_music_mw_status_t st;
    hcn_music_mw_track_t tr;
    hcn_music_mw_query_t *qq = NULL;
    int n = 0;

    hcn_music_mw_query_open(H, HCN_MUSIC_MW_SCOPE_QUEUE, NULL, HCN_MUSIC_MW_DEVICE_ANY, 0, &qq);
    while (!*stop) {
        st.size = sizeof(st);
        hcn_music_mw_get_status(H, &st);
        if (qq)
            hcn_music_mw_query_get(qq, n++ % 5, &tr);
    }
    hcn_music_mw_query_close(qq);
    return NULL;
}

static void gui_iteration(hcn_music_mw_query_t *qq, int *n)
{
    hcn_music_mw_status_t st;
    hcn_music_mw_track_t tr;
    uint8_t *data;
    size_t sz;
    int k;

    for (k = 0; k < 8; k++) {
        hcn_music_mw_poll(H);
        st.size = sizeof(st);
        if (hcn_music_mw_get_status(H, &st) == 0 && st.track.path[0]) {
            hcn_music_mw_lyrics_close(hcn_music_mw_lyrics_open(st.track.path));
            if (hcn_music_mw_get_art(st.track.path, &data, &sz, NULL) == 0)
                hcn_music_mw_free(data);
        }
        if (qq)
            hcn_music_mw_query_get(qq, (*n)++ % 5, &tr);
    }
}

static void test_status_race(void)
{
    pthread_t th;
    volatile int stop = 0;
    hcn_music_mw_status_t st;
    hcn_music_mw_query_t *qq = NULL;
    int i, n = 0;

    if (g_manual) {
        __atomic_store_n(&g_pump_run, 0, __ATOMIC_RELEASE);
        pthread_join(g_pump, NULL);
        hcn_music_mw_query_open(H, HCN_MUSIC_MW_SCOPE_QUEUE, NULL, HCN_MUSIC_MW_DEVICE_ANY, 0, &qq);
        for (i = 0; i < 4000; i++) {
            hcn_music_mw_play(H, i % 5);
            gui_iteration(qq, &n);
            if (i % 50 == 0)
                usleep(2000);
        }
        hcn_music_mw_query_close(qq);
        __atomic_store_n(&g_pump_run, 1, __ATOMIC_RELEASE);
        pthread_create(&g_pump, NULL, pump_loop, NULL);
    } else {
        pthread_create(&th, NULL, status_hammer, (void *)&stop);
        for (i = 0; i < 4000; i++) {
            hcn_music_mw_play(H, i % 5);
            if (i % 50 == 0)
                usleep(2000);
        }
        stop = 1;
        pthread_join(th, NULL);
    }
    usleep(300000);
    pthread_mutex_lock(&g_mu);
    g_nrec = 0;
    pthread_mutex_unlock(&g_mu);
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(H, &st) == 0);
}

static void test_toggle_light_and_long_paths(void)
{
    hcn_music_mw_query_t *all, *lite;
    hcn_music_mw_track_t a, b;
    hcn_music_mw_status_t st;
    hcn_music_mw_group_t g[16];
    char p1[512];
    int i, n, m, found = 0;

    play_title_via_search("song1", "Song1");
    path_of("Song1", p1, sizeof(p1));

    m = mark();
    CHECK(hcn_music_mw_toggle_favorite(H) == 1);
    CHECK(wait_event(HCN_MUSIC_MW_EV_FAVORITE, m, 3000) >= 0);
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(H, &st) == 0 && (st.track.flags & HCN_MUSIC_MW_TRK_FAVORITE));
    CHECK(hcn_music_mw_favorite_get(H, p1) == 1);

    all = open_q(HCN_MUSIC_MW_SCOPE_ALL, NULL);
    CHECK(hcn_music_mw_query_open(H, HCN_MUSIC_MW_SCOPE_ALL, NULL, HCN_MUSIC_MW_DEVICE_ANY, HCN_MUSIC_MW_QUERY_LIGHT, &lite) == 0 && lite);
    n = hcn_music_mw_query_count(all);
    CHECK(n == hcn_music_mw_query_count(lite));
    for (i = 0; i < n; i++) {
        CHECK(hcn_music_mw_query_get(all, i, &a) == 0 && hcn_music_mw_query_get(lite, i, &b) == 0);
        CHECK(strcmp(a.path, b.path) == 0 && !(b.flags & HCN_MUSIC_MW_TRK_FAVORITE));
        if (strcmp(a.path, p1) == 0) {
            CHECK(a.flags & HCN_MUSIC_MW_TRK_FAVORITE);
            found++;
        } else {
            CHECK(!(a.flags & HCN_MUSIC_MW_TRK_FAVORITE));
        }
    }
    CHECK(found == 1);
    hcn_music_mw_query_close(all);
    hcn_music_mw_query_close(lite);

    m = mark();
    CHECK(hcn_music_mw_toggle_favorite(H) == 0);
    CHECK(wait_event(HCN_MUSIC_MW_EV_FAVORITE, m, 3000) >= 0);
    CHECK(hcn_music_mw_favorite_get(H, p1) == 0);

    n = hcn_music_mw_group_count(H, HCN_MUSIC_MW_GROUP_FOLDER, HCN_MUSIC_MW_DEVICE_ANY);
    CHECK(n > 0 && hcn_music_mw_group_range(H, HCN_MUSIC_MW_GROUP_FOLDER, HCN_MUSIC_MW_DEVICE_ANY, 0, 16, g) == n);
    for (i = 0; i < n; i++)
        CHECK(strlen(g[i].name) > 0 && sizeof(g[i].name) == HCN_MUSIC_MW_PATH_MAX);
}

static void test_cue_second_device(void)
{
    hcn_music_mw_device_t dev;
    hcn_music_mw_query_t *q;
    hcn_music_mw_track_t t;
    int m, n, i, cue = 0;

    m = mark();
    fake_usb_plug(MNT2);
    CHECK(wait_event(HCN_MUSIC_MW_EV_SCAN_DONE, m, 20000) >= 0);
    CHECK(hcn_music_mw_device_count(H) == 2);
    dev.size = sizeof(dev);
    CHECK(hcn_music_mw_device_get(H, 1, &dev) == 0 && dev.state == HCN_MUSIC_MW_DEV_READY);
    CHECK(strcmp(dev.mount_point, MNT2) == 0);

    m = mark();
    CHECK(hcn_music_mw_device_select(H, 1) == 0);
    CHECK(wait_event(HCN_MUSIC_MW_EV_PLAYLIST, m, 5000) >= 0);
    q = open_q(HCN_MUSIC_MW_SCOPE_ALL, NULL);
    CHECK(q != NULL);
    n = q ? hcn_music_mw_query_count(q) : 0;
    for (i = 0; i < n; i++)
        if (hcn_music_mw_query_get(q, i, &t) == 0 && strncmp(t.title, "CueT", 4) == 0)
            cue++;
    if (GROUP_PLAY_WORKS) {
        CHECK(cue == 3);
    } else {
        CHECK(cue == 0);
        SKIP(KNOWN_BUG_CUE);
    }
    CHECK(n >= 1);
    hcn_music_mw_query_close(q);
    CHECK(hcn_music_mw_device_select(H, 0) == 0);
    CHECK(wait_count(5, 5000));
}

static void test_device_select_and_unplug(void)
{
    hcn_music_mw_device_t dev;
    hcn_music_mw_query_t *q = NULL;
    int m;

    CHECK(hcn_music_mw_device_select(H, 5) == HCN_MUSIC_MW_ENOENT);
    CHECK(hcn_music_mw_device_select(H, -1) == HCN_MUSIC_MW_ENOENT);
    m = mark();
    CHECK(hcn_music_mw_device_select(H, 0) == 0);
    CHECK(wait_event(HCN_MUSIC_MW_EV_PLAYLIST, m, 3000) >= 0);
    CHECK(wait_count(5, 3000));

    CHECK(hcn_music_mw_query_open(H, HCN_MUSIC_MW_SCOPE_ALL, NULL, 3, 0, &q) == HCN_MUSIC_MW_ENOENT && q == NULL);

    m = mark();
    fake_usb_unplug(MNT);
    CHECK(wait_event(HCN_MUSIC_MW_EV_DEVICE_REMOVED, m, 3000) >= 0);
    CHECK(hcn_music_mw_device_count(H) == 1);
    dev.size = sizeof(dev);
    CHECK(hcn_music_mw_device_get(H, 0, &dev) == 0 && strcmp(dev.mount_point, MNT2) == 0);
    CHECK(hcn_music_mw_device_get(H, 1, &dev) == HCN_MUSIC_MW_ENOENT);

    m = mark();
    fake_usb_unplug(MNT2);
    CHECK(wait_event(HCN_MUSIC_MW_EV_DEVICE_REMOVED, m, 3000) >= 0);
    CHECK(hcn_music_mw_device_count(H) == 0);
    dev.size = sizeof(dev);
    CHECK(hcn_music_mw_device_get(H, 0, &dev) == HCN_MUSIC_MW_ENOENT);
    CHECK(hcn_music_mw_query_open(H, HCN_MUSIC_MW_SCOPE_ALL, NULL, HCN_MUSIC_MW_DEVICE_ANY, 0, &q) == HCN_MUSIC_MW_ENOENT && q == NULL);
    CHECK(hcn_music_mw_group_count(H, HCN_MUSIC_MW_GROUP_ALBUM, HCN_MUSIC_MW_DEVICE_ANY) < 0);
}

int main(void)
{
    char cmd[256];
    system("rm -rf /data/music /tmp/hcn_stack && mkdir -p /data/music /tmp/hcn_stack");
    snprintf(cmd, sizeof(cmd), "python3 %s/gen_fixtures.py %s %s > /dev/null", getenv("HCN_TEST_DIR") ? getenv("HCN_TEST_DIR") : ".", MNT, MNT2);
    if (system(cmd) != 0) {
        printf("fixture generation failed\n");
        return 2;
    }
    test_lifecycle_and_scan();
    if (!H)
        return 1;
    test_all_and_ranges();
    test_groups_cross_checked();
    test_search();
    test_play_and_favorites();
    test_folder_group_search_queue_play();
    test_lyrics_art_tags();
    test_transport();
    test_status_race();
    test_toggle_light_and_long_paths();
    test_cue_second_device();
    test_device_select_and_unplug();
    if (g_manual) {
        __atomic_store_n(&g_pump_run, 0, __ATOMIC_RELEASE);
        pthread_join(g_pump, NULL);
    }
    hcn_music_mw_close(H);
    printf("hcn_music_mw stack (%s): %d checks, %d failed, %d skipped\n", g_manual ? "manual poll" : "own thread", g_checks, g_fail, g_skip);
    return g_fail ? 1 : 0;
}
