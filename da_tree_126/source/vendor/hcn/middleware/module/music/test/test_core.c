#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "hcn_music_mw.h"
#include "fake_music_app.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    hcn_music_mw_event_t ev;
    int32_t arg;
    pthread_t tid;
} rec_t;

static rec_t g_rec[64];
static int g_nrec;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static hcn_music_mw_t *g_h;
static int g_close_on_ev = -1;
#define CLOSE_EV_GET() __atomic_load_n(&g_close_on_ev, __ATOMIC_ACQUIRE)
#define CLOSE_EV_SET(v) __atomic_store_n(&g_close_on_ev, (v), __ATOMIC_RELEASE)
static int g_fail;
static int g_checks;

#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static void on_event(hcn_music_mw_event_t ev, int32_t arg, void *user)
{
    (void)user;
    pthread_mutex_lock(&g_mu);
    if (g_nrec < 64) {
        g_rec[g_nrec].ev = ev;
        g_rec[g_nrec].arg = arg;
        g_rec[g_nrec].tid = pthread_self();
        g_nrec++;
    }
    pthread_cond_broadcast(&g_cv);
    pthread_mutex_unlock(&g_mu);
    if ((int)ev == CLOSE_EV_GET())
        hcn_music_mw_close(__atomic_load_n(&g_h, __ATOMIC_ACQUIRE));
}

static int wait_events(int n, int ms)
{
    struct timespec ts;
    int ok;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    pthread_mutex_lock(&g_mu);
    while (g_nrec < n) {
        if (pthread_cond_timedwait(&g_cv, &g_mu, &ts) != 0)
            break;
    }
    ok = g_nrec >= n;
    pthread_mutex_unlock(&g_mu);
    return ok;
}

static void clear_events(void)
{
    pthread_mutex_lock(&g_mu);
    g_nrec = 0;
    pthread_mutex_unlock(&g_mu);
}

static hcn_music_mw_t *open_default(int *err)
{
    hcn_music_mw_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.size = sizeof(cfg);
    cfg.cb = on_event;
    return hcn_music_mw_open(&cfg, err);
}

static void test_open_close(void)
{
    hcn_music_mw_cfg_t cfg;
    int err = 99;
    hcn_music_mw_t *h;

    fake_reset();
    CHECK(hcn_music_mw_abi_check(HCN_MUSIC_MW_ABI_VERSION) == HCN_MUSIC_MW_OK);
    CHECK(hcn_music_mw_abi_check(HCN_MUSIC_MW_ABI_VERSION + 1) == HCN_MUSIC_MW_EINVAL);

    memset(&cfg, 0, sizeof(cfg));
    cfg.size = sizeof(cfg);
    cfg.db_path = "/tmp/x.db";
    CHECK(hcn_music_mw_open(&cfg, &err) == NULL && err == HCN_MUSIC_MW_ENOTSUP);
    cfg.db_path = NULL;
    cfg.max_tracks = 10;
    CHECK(hcn_music_mw_open(&cfg, &err) == NULL && err == HCN_MUSIC_MW_ENOTSUP);
    CHECK(fake.init_calls == 0);

    fake.init_rc = -3;
    CHECK(hcn_music_mw_open(NULL, &err) == NULL && err == HCN_MUSIC_MW_EIO);
    fake.init_rc = 0;

    h = open_default(&err);
    CHECK(h != NULL && err == HCN_MUSIC_MW_OK);
    CHECK(open_default(&err) == NULL && err == HCN_MUSIC_MW_ESTATE);
    CHECK(hcn_music_mw_pause(NULL) == HCN_MUSIC_MW_EINVAL);

    hcn_music_mw_close(h);
    CHECK(fake.deinit_calls == 1);
    CHECK(fake.save_calls == 1);
    CHECK(hcn_music_mw_pause(h) == HCN_MUSIC_MW_EINVAL);
    hcn_music_mw_close(h);
    CHECK(fake.deinit_calls == 1);

    h = open_default(&err);
    CHECK(h != NULL);
    hcn_music_mw_close(h);
    CHECK(fake.deinit_calls == 2);
}

static void test_events_and_threads(void)
{
    int err;
    hcn_music_mw_t *h;
    pthread_t self = pthread_self();

    fake_reset();
    clear_events();
    h = open_default(&err);
    CHECK(h != NULL);

    CHECK(hcn_music_mw_play(h, 3) == HCN_MUSIC_MW_OK);
    CHECK(fake.last_play == 3);
    CHECK(wait_events(3, 2000));
    pthread_mutex_lock(&g_mu);
    CHECK(g_nrec == 3);
    CHECK(g_rec[0].ev == HCN_MUSIC_MW_EV_STATE && g_rec[0].arg == HCN_MUSIC_MW_ST_PLAYING);
    CHECK(g_rec[1].ev == HCN_MUSIC_MW_EV_TRACK && g_rec[1].arg == 3);
    CHECK(g_rec[2].ev == HCN_MUSIC_MW_EV_POSITION && g_rec[2].arg == 1000);
    CHECK(!pthread_equal(g_rec[0].tid, self));
    CHECK(pthread_equal(g_rec[0].tid, g_rec[1].tid) && pthread_equal(g_rec[1].tid, g_rec[2].tid));
    pthread_mutex_unlock(&g_mu);

    clear_events();
    fake_emit(APP_EVENT_STATE_CHANGED, PLAYER_STATE_PAUSED);
    fake_emit(APP_EVENT_STATE_CHANGED, PLAYER_STATE_STOPPED);
    fake_emit(APP_EVENT_STATE_CHANGED, 4);
    fake_emit(APP_EVENT_ERROR, 0);
    fake_emit(APP_EVENT_PLAYLIST_CHANGED, 1);
    fake_emit(APP_EVENT_STORAGE_MOUNTED, 0);
    fake_emit(APP_EVENT_STORAGE_UNMOUNTED, 0);
    fake_emit(APP_EVENT_SCAN_STARTED, 0);
    fake_emit(APP_EVENT_SCAN_PROGRESS, 0);
    fake_emit(APP_EVENT_SCAN_FINISHED, 0);
    fake_emit(APP_EVENT_FAVORITE_CHANGED, 1);
    fake_emit((music_app_event_t)99, 0);
    fake_emit(APP_EVENT_TRACK_CHANGED, 7);
    CHECK(wait_events(12, 2000));
    pthread_mutex_lock(&g_mu);
    CHECK(g_nrec == 12);
    CHECK(g_rec[0].ev == HCN_MUSIC_MW_EV_STATE && g_rec[0].arg == HCN_MUSIC_MW_ST_PAUSED);
    CHECK(g_rec[1].ev == HCN_MUSIC_MW_EV_STATE && g_rec[1].arg == HCN_MUSIC_MW_ST_STOPPED);
    CHECK(g_rec[2].ev == HCN_MUSIC_MW_EV_STATE && g_rec[2].arg == HCN_MUSIC_MW_ST_ENDED);
    CHECK(g_rec[3].ev == HCN_MUSIC_MW_EV_ERROR && g_rec[3].arg == HCN_MUSIC_MW_EIO);
    CHECK(g_rec[4].ev == HCN_MUSIC_MW_EV_PLAYLIST && g_rec[4].arg == 1);
    CHECK(g_rec[5].ev == HCN_MUSIC_MW_EV_DEVICE_ADDED && g_rec[6].ev == HCN_MUSIC_MW_EV_DEVICE_REMOVED && g_rec[7].ev == HCN_MUSIC_MW_EV_SCAN_STARTED);
    CHECK(g_rec[8].ev == HCN_MUSIC_MW_EV_SCAN_PROGRESS);
    CHECK(g_rec[9].ev == HCN_MUSIC_MW_EV_SCAN_DONE);
    CHECK(g_rec[10].ev == HCN_MUSIC_MW_EV_FAVORITE && g_rec[10].arg == 1);
    CHECK(g_rec[11].ev == HCN_MUSIC_MW_EV_TRACK && g_rec[11].arg == 7);
    pthread_mutex_unlock(&g_mu);

    hcn_music_mw_close(h);
}

static void test_controls(void)
{
    int err;
    hcn_music_mw_t *h;

    fake_reset();
    h = open_default(&err);
    CHECK(h != NULL);

    CHECK(hcn_music_mw_pause(h) == 0 && fake.pause_calls == 1);
    CHECK(hcn_music_mw_resume(h) == 0 && fake.resume_calls == 1);
    CHECK(hcn_music_mw_toggle(h) == 0 && fake.toggle_calls == 1);
    CHECK(hcn_music_mw_stop(h) == 0 && fake.stop_calls == 1);
    CHECK(hcn_music_mw_next(h) == 0 && fake.next_calls == 1);
    CHECK(hcn_music_mw_prev(h) == 0 && fake.prev_calls == 1);
    CHECK(hcn_music_mw_seek(h, 12345) == 0 && fake.last_seek == 12345);
    CHECK(hcn_music_mw_seek(h, -1) == HCN_MUSIC_MW_EINVAL && fake.last_seek == 12345);

    CHECK(hcn_music_mw_set_mode(h, HCN_MUSIC_MW_MODE_SEQUENCE) == 0 && fake.last_mode == PLAY_MODE_SEQUENTIAL);
    CHECK(hcn_music_mw_set_mode(h, HCN_MUSIC_MW_MODE_LOOP_ALL) == 0 && fake.last_mode == PLAY_MODE_REPEAT_ALL);
    CHECK(hcn_music_mw_set_mode(h, HCN_MUSIC_MW_MODE_LOOP_ONE) == 0 && fake.last_mode == PLAY_MODE_REPEAT_ONE);
    CHECK(hcn_music_mw_set_mode(h, HCN_MUSIC_MW_MODE_SHUFFLE) == 0 && fake.last_mode == PLAY_MODE_SHUFFLE);
    fake.last_mode = -9;
    CHECK(hcn_music_mw_set_mode(h, (hcn_music_mw_mode_t)4) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_set_mode(h, (hcn_music_mw_mode_t)-1) == HCN_MUSIC_MW_EINVAL);
    CHECK(fake.last_mode == -9);

    fake.locked = 1;
    CHECK(hcn_music_mw_play(h, 1) == HCN_MUSIC_MW_EBUSY);
    CHECK(hcn_music_mw_next(h) == HCN_MUSIC_MW_EBUSY);
    CHECK(hcn_music_mw_prev(h) == HCN_MUSIC_MW_EBUSY);
    fake.locked = 0;

    CHECK(hcn_music_mw_suspend(h) == 0 && fake.acc_off == 1);
    CHECK(hcn_music_mw_wake(h) == 0 && fake.acc_on == 1);
    CHECK(hcn_music_mw_restore_last(h, 0) == 0 && fake.restore_calls == 1);
    CHECK(hcn_music_mw_restore_last(h, 1) == HCN_MUSIC_MW_ENOTSUP && fake.restore_calls == 1);
    CHECK(hcn_music_mw_scan(h, HCN_MUSIC_MW_DEVICE_ANY, HCN_MUSIC_MW_SCAN_FULL) == 0 && fake.rescan_calls == 1);
    CHECK(hcn_music_mw_scan(h, 0, 0) == HCN_MUSIC_MW_ENOTSUP && fake.rescan_calls == 1);

    hcn_music_mw_close(h);
}

static void test_status(void)
{
    int err;
    hcn_music_mw_t *h;
    hcn_music_mw_status_t st;
    hcn_music_mw_device_t dev;

    fake_reset();
    h = open_default(&err);
    CHECK(h != NULL);

    memset(&st, 0xAB, sizeof(st));
    st.size = sizeof(st) - 1;
    CHECK(hcn_music_mw_get_status(h, &st) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_get_status(h, NULL) == HCN_MUSIC_MW_EINVAL);

    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0);
    CHECK(st.size == sizeof(st) && st.state == HCN_MUSIC_MW_ST_IDLE && st.track.path[0] == '\0');

    fake.playlist_count = 11;
    fake_set_playing(4, 5000, 200000);
    fake.is_fav = 1;
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0);
    CHECK(st.state == HCN_MUSIC_MW_ST_PLAYING);
    CHECK(st.mode == HCN_MUSIC_MW_MODE_LOOP_ALL);
    CHECK(st.index == 4 && st.count == 11);
    CHECK(st.position_ms == 5000 && st.duration_ms == 200000);
    CHECK(st.backend == HCN_MUSIC_MW_BACKEND_NONE);
    CHECK(st.track.size == sizeof(st.track) && st.track.uid == 77 && st.track.track_no == 5);
    CHECK(st.track.duration_ms == 200000 && st.track.file_size == 4096);
    CHECK(strcmp(st.track.path, "/mnt/usb/a/b.mp3") == 0 && strcmp(st.track.folder, "/mnt/usb/a") == 0);
    CHECK(strcmp(st.track.title, "Title") == 0 && strcmp(st.track.artist, "Artist") == 0 && strcmp(st.track.album, "Album") == 0);
    CHECK((st.track.flags & HCN_MUSIC_MW_TRK_TAGGED) && (st.track.flags & HCN_MUSIC_MW_TRK_FAVORITE));

    fake.is_fav = 0;
    fake.locked = 1;
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0);
    CHECK(st.busy == 1 && st.state == HCN_MUSIC_MW_ST_PLAYING);
    CHECK(!(st.track.flags & HCN_MUSIC_MW_TRK_FAVORITE));
    fake.locked = 0;
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0 && st.busy == 0);

    fake_set_state(PLAYER_STATE_PAUSED);
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0 && st.state == HCN_MUSIC_MW_ST_PAUSED);

    dev.size = sizeof(dev);
    fake.dev_count = 1;
    CHECK(hcn_music_mw_device_count(h) == 1);
    fake_set_device(1, 1, 0, 42);
    CHECK(hcn_music_mw_device_get(h, 0, &dev) == 0);
    CHECK(dev.id == 0 && dev.state == HCN_MUSIC_MW_DEV_SCANNING && dev.track_count == 42);
    CHECK(strcmp(dev.mount_point, "/mnt/usb") == 0 && strcmp(dev.label, "UUID-1") == 0);
    fake_set_device(1, 0, 1, 42);
    dev.size = sizeof(dev);
    CHECK(hcn_music_mw_device_get(h, 0, &dev) == 0 && dev.state == HCN_MUSIC_MW_DEV_READY);
    fake_set_device(1, 0, 0, 0);
    dev.size = sizeof(dev);
    CHECK(hcn_music_mw_device_get(h, 0, &dev) == 0 && dev.state == HCN_MUSIC_MW_DEV_IDLE);
    CHECK(hcn_music_mw_device_get(h, 1, &dev) == HCN_MUSIC_MW_ENOENT);
    fake_set_device(0, 0, 0, 0);
    CHECK(hcn_music_mw_device_get(h, 0, &dev) == HCN_MUSIC_MW_ENOENT);
    dev.size = 3;
    CHECK(hcn_music_mw_device_get(h, 0, &dev) == HCN_MUSIC_MW_EINVAL);

    hcn_music_mw_close(h);
}

static void test_status_kinds_and_actions(void)
{
    int err, i;
    hcn_music_mw_t *h;
    hcn_music_mw_status_t st;
    hcn_music_mw_device_t dev;
    hcn_music_mw_query_t *q = NULL;
    uint8_t *data = (uint8_t *)1;
    size_t sz = 9;
    const char *mime = "x";

    fake_reset();
    h = open_default(&err);
    CHECK(h != NULL);

    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0 && st.device_id == 0);
    for (i = HCN_MUSIC_MW_QUEUE_DEVICE; i <= HCN_MUSIC_MW_QUEUE_ARTIST; i++) {
        fake_set_queue_kind(i);
        st.size = sizeof(st);
        CHECK(hcn_music_mw_get_status(h, &st) == 0 && st.queue_kind == i);
    }

    fake.dev_count = 1;
    for (i = HCN_MUSIC_MW_DEVKIND_USB; i <= HCN_MUSIC_MW_DEVKIND_FLASH; i++) {
        fake_set_device_type(i);
        fake_set_device(1, 0, 1, 3);
        dev.size = sizeof(dev);
        CHECK(hcn_music_mw_device_get(h, 0, &dev) == 0 && dev.kind == i);
    }

    CHECK(hcn_music_mw_seek_by(h, 5000) == 0 && fake.fwd == 5000 && fake.bwd == 0);
    CHECK(hcn_music_mw_seek_by(h, -3000) == 0 && fake.bwd == 3000);
    fake.fwd = fake.bwd = 0;
    CHECK(hcn_music_mw_seek_by(h, 0) == 0 && fake.fwd == 0 && fake.bwd == 0);

    CHECK(hcn_music_mw_device_select(h, 0) == 0 && fake.switch_calls == 1 && fake.last_switch == 0);
    CHECK(hcn_music_mw_device_select(h, 1) == HCN_MUSIC_MW_ENOENT && fake.switch_calls == 1);
    CHECK(hcn_music_mw_device_select(h, -1) == HCN_MUSIC_MW_ENOENT);
    CHECK(hcn_music_mw_queue_restore(h) == 0 && fake.restore_full == 1);
    CHECK(hcn_music_mw_queue_restore(NULL) == HCN_MUSIC_MW_EINVAL);

    CHECK(hcn_music_mw_extract_art(NULL, &data, &sz, &mime) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_extract_art("/x.mp3", &data, &sz, &mime) == HCN_MUSIC_MW_ENOENT);
    CHECK(data == NULL && sz == 0 && mime == NULL && fake.extract_calls == 1);

    CHECK(hcn_music_mw_query_open(h, HCN_MUSIC_MW_SCOPE_RECENT, NULL, HCN_MUSIC_MW_DEVICE_ANY, 0, &q) == HCN_MUSIC_MW_ENOTSUP && q == NULL);
    CHECK(hcn_music_mw_query_open(h, HCN_MUSIC_MW_SCOPE_FOLDER, NULL, HCN_MUSIC_MW_DEVICE_ANY, 0, &q) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_query_open(h, (hcn_music_mw_scope_t)99, NULL, HCN_MUSIC_MW_DEVICE_ANY, 0, &q) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_query_open(h, HCN_MUSIC_MW_SCOPE_FAVORITES, NULL, HCN_MUSIC_MW_DEVICE_ANY, 0, &q) == 0 && q);
    CHECK(hcn_music_mw_query_count(q) == 0);
    hcn_music_mw_query_close(q);
    CHECK(hcn_music_mw_query_open(h, HCN_MUSIC_MW_SCOPE_QUEUE, NULL, HCN_MUSIC_MW_DEVICE_ANY, 0, &q) == 0 && q);
    CHECK(hcn_music_mw_query_count(q) == fake.playlist_count);
    hcn_music_mw_query_close(q);

    CHECK(hcn_music_mw_lyrics_open("/x.mp3") == NULL);
    CHECK(hcn_music_mw_toggle_favorite(NULL) == HCN_MUSIC_MW_EINVAL);
    fake_set_playing(0, 0, 1000);
    fake.is_fav = 0;
    CHECK(hcn_music_mw_toggle_favorite(h) == 1 && fake.toggle_fav_calls == 1);
    CHECK(hcn_music_mw_toggle_favorite(h) == 0 && fake.toggle_fav_calls == 2);
    hcn_music_mw_close(h);
}

static void test_current_validation(void)
{
    int err;
    hcn_music_mw_t *h;
    hcn_music_mw_status_t st;
    hcn_music_mw_lyrics_t *l;
    uint8_t *data = (uint8_t *)1;
    size_t sz = 5;
    MusicInfo outside;

    fake_reset();
    h = open_default(&err);
    CHECK(h != NULL);
    memset(&outside, 0, sizeof(outside));
    strcpy(outside.filepath, "/mnt/usb/a/b.mp3");

    fake_set_playing(0, 1000, 5000);
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0 && strcmp(st.track.title, "Title") == 0);

    fake_set_current_ptr(NULL);
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0 && st.track.path[0] == '\0' && st.state == HCN_MUSIC_MW_ST_PLAYING);
    CHECK(hcn_music_mw_toggle_favorite(h) == HCN_MUSIC_MW_ENOENT);

    fake_set_current_ptr((const MusicInfo *)(uintptr_t)0x10);
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0 && st.track.path[0] == '\0');
    CHECK(hcn_music_mw_toggle_favorite(h) == HCN_MUSIC_MW_ENOENT);
    CHECK(hcn_music_mw_lyrics_open("/mnt/usb/a/b.mp3") == NULL);
    CHECK(hcn_music_mw_get_art("/mnt/usb/a/b.mp3", &data, &sz, NULL) == HCN_MUSIC_MW_ENOENT && data == NULL);

    fake_set_current_ptr(&outside);
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0 && st.track.path[0] == '\0');
    l = hcn_music_mw_lyrics_open("/mnt/usb/a/b.mp3");
    CHECK(l == NULL);

    fake_set_playing(0, 1000, 5000);
    fake_set_list_items(0);
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0 && st.track.path[0] == '\0');
    fake_set_list_items(1);
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0 && strcmp(st.track.title, "Title") == 0);

    fake.is_fav = 1;
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0 && (st.track.flags & HCN_MUSIC_MW_TRK_FAVORITE));
    fake.is_fav = 0;
    st.size = sizeof(st);
    CHECK(hcn_music_mw_get_status(h, &st) == 0 && !(st.track.flags & HCN_MUSIC_MW_TRK_FAVORITE));
    hcn_music_mw_close(h);
}

static void test_manual_poll(void)
{
    hcn_music_mw_cfg_t cfg;
    hcn_music_mw_t *h;
    pthread_t self = pthread_self();
    int err = 0, n0;

    fake_reset();
    clear_events();
    memset(&cfg, 0, sizeof(cfg));
    cfg.size = sizeof(cfg);
    cfg.cb = on_event;
    cfg.flags = 0x80;
    CHECK(hcn_music_mw_open(&cfg, &err) == NULL && err == HCN_MUSIC_MW_EINVAL);
    CHECK(fake.init_calls == 0);

    cfg.flags = HCN_MUSIC_MW_CFG_MANUAL_POLL;
    h = hcn_music_mw_open(&cfg, &err);
    CHECK(h != NULL && err == 0);

    fake_emit(APP_EVENT_TRACK_CHANGED, 4);
    fake_emit(APP_EVENT_STATE_CHANGED, PLAYER_STATE_PLAYING);
    usleep(80000);
    pthread_mutex_lock(&g_mu);
    n0 = g_nrec;
    pthread_mutex_unlock(&g_mu);
    CHECK(n0 == 0);

    CHECK(hcn_music_mw_poll(h) == 0);
    pthread_mutex_lock(&g_mu);
    CHECK(g_nrec == 2);
    CHECK(g_rec[0].ev == HCN_MUSIC_MW_EV_TRACK && g_rec[0].arg == 4);
    CHECK(g_rec[1].ev == HCN_MUSIC_MW_EV_STATE && g_rec[1].arg == HCN_MUSIC_MW_ST_PLAYING);
    CHECK(pthread_equal(g_rec[0].tid, self) && pthread_equal(g_rec[1].tid, self));
    pthread_mutex_unlock(&g_mu);
    CHECK(hcn_music_mw_poll(h) == 0);
    CHECK(hcn_music_mw_poll(NULL) == HCN_MUSIC_MW_EINVAL);

    clear_events();
    __atomic_store_n(&g_h, h, __ATOMIC_RELEASE);
    __atomic_store_n(&g_close_on_ev, HCN_MUSIC_MW_EV_TRACK, __ATOMIC_RELEASE);
    fake_emit(APP_EVENT_TRACK_CHANGED, 1);
    CHECK(hcn_music_mw_poll(h) == 0);
    __atomic_store_n(&g_close_on_ev, -1, __ATOMIC_RELEASE);
    CHECK(fake.deinit_calls == 0);
    CHECK(hcn_music_mw_pause(h) == 0);

    hcn_music_mw_close(h);
    CHECK(fake.deinit_calls == 1);
    CHECK(hcn_music_mw_poll(h) == HCN_MUSIC_MW_EINVAL);
    __atomic_store_n(&g_h, NULL, __ATOMIC_RELEASE);

    h = open_default(&err);
    CHECK(h != NULL);
    CHECK(hcn_music_mw_poll(h) == HCN_MUSIC_MW_ESTATE);
    hcn_music_mw_close(h);
}

static void test_close_from_callback(void)
{
    int err;

    fake_reset();
    clear_events();
    __atomic_store_n(&g_h, open_default(&err), __ATOMIC_RELEASE);
    CHECK(g_h != NULL);
    CLOSE_EV_SET(HCN_MUSIC_MW_EV_TRACK);
    fake_emit(APP_EVENT_TRACK_CHANGED, 1);
    CHECK(wait_events(1, 2000));
    CLOSE_EV_SET(-1);
    CHECK(fake.deinit_calls == 0);
    CHECK(hcn_music_mw_pause(g_h) == 0);
    hcn_music_mw_close(g_h);
    CHECK(fake.deinit_calls == 1);
    g_h = NULL;
}

static void test_unsupported_and_edges(void)
{
    int err;
    hcn_music_mw_t *h;
    hcn_music_mw_query_t *q = (hcn_music_mw_query_t *)1;
    hcn_music_mw_track_t t;
    uint8_t *data = (uint8_t *)1;
    size_t sz = 9;
    const char *mime = "x";
    int32_t id;
    FILE *f;

    fake_reset();
    h = open_default(&err);
    CHECK(h != NULL);

    CHECK(hcn_music_mw_device_attach(h, "/mnt/x", "x", &id) == HCN_MUSIC_MW_ENOTSUP);
    CHECK(hcn_music_mw_device_detach(h, 0) == HCN_MUSIC_MW_ENOTSUP);
    CHECK(hcn_music_mw_scan_cancel(h, 0) == HCN_MUSIC_MW_ENOTSUP);

    CHECK(hcn_music_mw_query_open(h, HCN_MUSIC_MW_SCOPE_ALL, NULL, HCN_MUSIC_MW_DEVICE_ANY, 0, &q) == HCN_MUSIC_MW_ENOENT && q == NULL);
    CHECK(hcn_music_mw_query_open(NULL, HCN_MUSIC_MW_SCOPE_ALL, NULL, HCN_MUSIC_MW_DEVICE_ANY, 0, &q) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_query_count(NULL) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_query_get(NULL, 0, &t) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_query_range(NULL, 0, 1, &t) == HCN_MUSIC_MW_EINVAL);
    hcn_music_mw_query_close(NULL);

    CHECK(hcn_music_mw_group_count(h, HCN_MUSIC_MW_GROUP_ALBUM, HCN_MUSIC_MW_DEVICE_ANY) == HCN_MUSIC_MW_ENOENT);
    CHECK(hcn_music_mw_group_count(NULL, HCN_MUSIC_MW_GROUP_ALBUM, HCN_MUSIC_MW_DEVICE_ANY) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_set_queue(h, NULL) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_play_query(h, NULL, 0) == HCN_MUSIC_MW_EINVAL);

    CHECK(hcn_music_mw_favorite_set(h, "/a", 1) == HCN_MUSIC_MW_ENOENT);
    CHECK(hcn_music_mw_favorite_set(h, "", 1) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_favorite_set(h, "/a", 0) == HCN_MUSIC_MW_OK);
    CHECK(hcn_music_mw_favorite_get(h, "/a") == 0);

    CHECK(hcn_music_mw_read_tags("/no/such/file.mp3", &t) == HCN_MUSIC_MW_ENOENT);
    CHECK(hcn_music_mw_read_tags(NULL, &t) == HCN_MUSIC_MW_EINVAL);
    f = fopen("/tmp/hcn_core_tagfile.mp3", "w");
    fputs("x", f);
    fclose(f);
    CHECK(hcn_music_mw_read_tags("/tmp/hcn_core_tagfile.mp3", &t) == HCN_MUSIC_MW_EDECODE);
    remove("/tmp/hcn_core_tagfile.mp3");

    CHECK(hcn_music_mw_get_art("/a", &data, &sz, &mime) == HCN_MUSIC_MW_ENOENT && data == NULL && sz == 0 && mime == NULL);
    CHECK(hcn_music_mw_get_art(NULL, &data, &sz, &mime) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_lyrics_open("/a") == NULL);
    CHECK(hcn_music_mw_lyrics_count(NULL) == HCN_MUSIC_MW_EINVAL);
    CHECK(hcn_music_mw_lyrics_find(NULL, 0) == -1);
    hcn_music_mw_lyrics_close(NULL);
    hcn_music_mw_free(NULL);
    hcn_music_mw_close(h);
}

int main(void)
{
    test_open_close();
    test_events_and_threads();
    test_controls();
    test_status();
    test_status_kinds_and_actions();
    test_manual_poll();
    test_current_validation();
    test_close_from_callback();
    test_unsupported_and_edges();
    printf("hcn_music core: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
