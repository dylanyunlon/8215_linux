#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "hcn_music.h"
#include "fake_music_app.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct {
    hcn_music_event_t ev;
    int32_t arg;
    pthread_t tid;
} rec_t;

static rec_t g_rec[64];
static int g_nrec;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static hcn_music_t *g_h;
static int g_close_on_ev = -1;
#define CLOSE_EV_GET() __atomic_load_n(&g_close_on_ev, __ATOMIC_ACQUIRE)
#define CLOSE_EV_SET(v) __atomic_store_n(&g_close_on_ev, (v), __ATOMIC_RELEASE)
static int g_fail;
static int g_checks;

#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static void on_event(hcn_music_event_t ev, int32_t arg, void *user)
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
        hcn_music_close(__atomic_load_n(&g_h, __ATOMIC_ACQUIRE));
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

static hcn_music_t *open_default(int *err)
{
    hcn_music_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.size = sizeof(cfg);
    cfg.cb = on_event;
    return hcn_music_open(&cfg, err);
}

static void test_open_close(void)
{
    hcn_music_cfg_t cfg;
    int err = 99;
    hcn_music_t *h;

    fake_reset();
    CHECK(hcn_music_abi_check(HCN_MUSIC_ABI_VERSION) == HCN_MUSIC_OK);
    CHECK(hcn_music_abi_check(HCN_MUSIC_ABI_VERSION + 1) == HCN_MUSIC_EINVAL);

    memset(&cfg, 0, sizeof(cfg));
    cfg.size = sizeof(cfg);
    cfg.db_path = "/tmp/x.db";
    CHECK(hcn_music_open(&cfg, &err) == NULL && err == HCN_MUSIC_ENOTSUP);
    cfg.db_path = NULL;
    cfg.max_tracks = 10;
    CHECK(hcn_music_open(&cfg, &err) == NULL && err == HCN_MUSIC_ENOTSUP);
    CHECK(fake.init_calls == 0);

    fake.init_rc = -3;
    CHECK(hcn_music_open(NULL, &err) == NULL && err == HCN_MUSIC_EIO);
    fake.init_rc = 0;

    h = open_default(&err);
    CHECK(h != NULL && err == HCN_MUSIC_OK);
    CHECK(open_default(&err) == NULL && err == HCN_MUSIC_ESTATE);
    CHECK(hcn_music_pause(NULL) == HCN_MUSIC_EINVAL);

    hcn_music_close(h);
    CHECK(fake.deinit_calls == 1);
    CHECK(fake.save_calls == 1);
    CHECK(hcn_music_pause(h) == HCN_MUSIC_EINVAL);
    hcn_music_close(h);
    CHECK(fake.deinit_calls == 1);

    h = open_default(&err);
    CHECK(h != NULL);
    hcn_music_close(h);
    CHECK(fake.deinit_calls == 2);
}

static void test_events_and_threads(void)
{
    int err;
    hcn_music_t *h;
    pthread_t self = pthread_self();

    fake_reset();
    clear_events();
    h = open_default(&err);
    CHECK(h != NULL);

    CHECK(hcn_music_play(h, 3) == HCN_MUSIC_OK);
    CHECK(fake.last_play == 3);
    CHECK(wait_events(3, 2000));
    pthread_mutex_lock(&g_mu);
    CHECK(g_nrec == 3);
    CHECK(g_rec[0].ev == HCN_MUSIC_EV_STATE && g_rec[0].arg == HCN_MUSIC_ST_PLAYING);
    CHECK(g_rec[1].ev == HCN_MUSIC_EV_TRACK && g_rec[1].arg == 3);
    CHECK(g_rec[2].ev == HCN_MUSIC_EV_POSITION && g_rec[2].arg == 1000);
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
    CHECK(g_rec[0].ev == HCN_MUSIC_EV_STATE && g_rec[0].arg == HCN_MUSIC_ST_PAUSED);
    CHECK(g_rec[1].ev == HCN_MUSIC_EV_STATE && g_rec[1].arg == HCN_MUSIC_ST_STOPPED);
    CHECK(g_rec[2].ev == HCN_MUSIC_EV_STATE && g_rec[2].arg == HCN_MUSIC_ST_STOPPED);
    CHECK(g_rec[3].ev == HCN_MUSIC_EV_ERROR && g_rec[3].arg == HCN_MUSIC_EIO);
    CHECK(g_rec[4].ev == HCN_MUSIC_EV_PLAYLIST && g_rec[4].arg == 1);
    CHECK(g_rec[5].ev == HCN_MUSIC_EV_DEVICE && g_rec[6].ev == HCN_MUSIC_EV_DEVICE && g_rec[7].ev == HCN_MUSIC_EV_DEVICE);
    CHECK(g_rec[8].ev == HCN_MUSIC_EV_SCAN_PROGRESS);
    CHECK(g_rec[9].ev == HCN_MUSIC_EV_SCAN_DONE);
    CHECK(g_rec[10].ev == HCN_MUSIC_EV_FAVORITE && g_rec[10].arg == 1);
    CHECK(g_rec[11].ev == HCN_MUSIC_EV_TRACK && g_rec[11].arg == 7);
    pthread_mutex_unlock(&g_mu);

    hcn_music_close(h);
}

static void test_controls(void)
{
    int err;
    hcn_music_t *h;

    fake_reset();
    h = open_default(&err);
    CHECK(h != NULL);

    CHECK(hcn_music_pause(h) == 0 && fake.pause_calls == 1);
    CHECK(hcn_music_resume(h) == 0 && fake.resume_calls == 1);
    CHECK(hcn_music_toggle(h) == 0 && fake.toggle_calls == 1);
    CHECK(hcn_music_stop(h) == 0 && fake.stop_calls == 1);
    CHECK(hcn_music_next(h) == 0 && fake.next_calls == 1);
    CHECK(hcn_music_prev(h) == 0 && fake.prev_calls == 1);
    CHECK(hcn_music_seek(h, 12345) == 0 && fake.last_seek == 12345);
    CHECK(hcn_music_seek(h, -1) == HCN_MUSIC_EINVAL && fake.last_seek == 12345);

    CHECK(hcn_music_set_mode(h, HCN_MUSIC_MODE_SEQUENCE) == 0 && fake.last_mode == PLAY_MODE_SEQUENTIAL);
    CHECK(hcn_music_set_mode(h, HCN_MUSIC_MODE_LOOP_ALL) == 0 && fake.last_mode == PLAY_MODE_REPEAT_ALL);
    CHECK(hcn_music_set_mode(h, HCN_MUSIC_MODE_LOOP_ONE) == 0 && fake.last_mode == PLAY_MODE_REPEAT_ONE);
    CHECK(hcn_music_set_mode(h, HCN_MUSIC_MODE_SHUFFLE) == 0 && fake.last_mode == PLAY_MODE_SHUFFLE);
    fake.last_mode = -9;
    CHECK(hcn_music_set_mode(h, (hcn_music_mode_t)4) == HCN_MUSIC_EINVAL);
    CHECK(hcn_music_set_mode(h, (hcn_music_mode_t)-1) == HCN_MUSIC_EINVAL);
    CHECK(fake.last_mode == -9);

    fake.locked = 1;
    CHECK(hcn_music_play(h, 1) == HCN_MUSIC_EBUSY);
    CHECK(hcn_music_next(h) == HCN_MUSIC_EBUSY);
    CHECK(hcn_music_prev(h) == HCN_MUSIC_EBUSY);
    fake.locked = 0;

    CHECK(hcn_music_suspend(h) == 0 && fake.acc_off == 1);
    CHECK(hcn_music_wake(h) == 0 && fake.acc_on == 1);
    CHECK(hcn_music_restore_last(h, 0) == 0 && fake.restore_calls == 1);
    CHECK(hcn_music_restore_last(h, 1) == HCN_MUSIC_ENOTSUP && fake.restore_calls == 1);
    CHECK(hcn_music_scan(h, HCN_MUSIC_DEVICE_ANY, HCN_MUSIC_SCAN_FULL) == 0 && fake.rescan_calls == 1);
    CHECK(hcn_music_scan(h, 0, 0) == HCN_MUSIC_ENOTSUP && fake.rescan_calls == 1);

    hcn_music_close(h);
}

static void test_status(void)
{
    int err;
    hcn_music_t *h;
    hcn_music_status_t st;
    hcn_music_device_t dev;

    fake_reset();
    h = open_default(&err);
    CHECK(h != NULL);

    memset(&st, 0xAB, sizeof(st));
    st.size = sizeof(st) - 1;
    CHECK(hcn_music_get_status(h, &st) == HCN_MUSIC_EINVAL);
    CHECK(hcn_music_get_status(h, NULL) == HCN_MUSIC_EINVAL);

    st.size = sizeof(st);
    CHECK(hcn_music_get_status(h, &st) == 0);
    CHECK(st.size == sizeof(st) && st.state == HCN_MUSIC_ST_IDLE && st.track.path[0] == '\0');

    fake.playlist_count = 11;
    fake_set_playing(4, 5000, 200000);
    fake.is_fav = 1;
    st.size = sizeof(st);
    CHECK(hcn_music_get_status(h, &st) == 0);
    CHECK(st.state == HCN_MUSIC_ST_PLAYING);
    CHECK(st.mode == HCN_MUSIC_MODE_LOOP_ALL);
    CHECK(st.index == 4 && st.count == 11);
    CHECK(st.position_ms == 5000 && st.duration_ms == 200000);
    CHECK(st.backend == HCN_MUSIC_BACKEND_NONE);
    CHECK(st.track.size == sizeof(st.track) && st.track.uid == 77 && st.track.track_no == 5);
    CHECK(st.track.duration_ms == 200000 && st.track.file_size == 4096);
    CHECK(strcmp(st.track.path, "/mnt/usb/a/b.mp3") == 0 && strcmp(st.track.folder, "/mnt/usb/a") == 0);
    CHECK(strcmp(st.track.title, "Title") == 0 && strcmp(st.track.artist, "Artist") == 0 && strcmp(st.track.album, "Album") == 0);
    CHECK((st.track.flags & HCN_MUSIC_TRK_TAGGED) && (st.track.flags & HCN_MUSIC_TRK_FAVORITE));

    fake.is_fav = 0;
    fake.locked = 1;
    st.size = sizeof(st);
    CHECK(hcn_music_get_status(h, &st) == 0);
    CHECK(st.state == HCN_MUSIC_ST_PREPARING);
    CHECK(!(st.track.flags & HCN_MUSIC_TRK_FAVORITE));
    fake.locked = 0;

    fake_set_state(PLAYER_STATE_PAUSED);
    st.size = sizeof(st);
    CHECK(hcn_music_get_status(h, &st) == 0 && st.state == HCN_MUSIC_ST_PAUSED);

    dev.size = sizeof(dev);
    fake.dev_count = 1;
    CHECK(hcn_music_device_count(h) == 1);
    fake_set_device(1, 1, 0, 42);
    CHECK(hcn_music_device_get(h, 0, &dev) == 0);
    CHECK(dev.id == 0 && dev.state == HCN_MUSIC_DEV_SCANNING && dev.track_count == 42);
    CHECK(strcmp(dev.mount_point, "/mnt/usb") == 0 && strcmp(dev.label, "UUID-1") == 0);
    fake_set_device(1, 0, 1, 42);
    dev.size = sizeof(dev);
    CHECK(hcn_music_device_get(h, 0, &dev) == 0 && dev.state == HCN_MUSIC_DEV_READY);
    fake_set_device(1, 0, 0, 0);
    dev.size = sizeof(dev);
    CHECK(hcn_music_device_get(h, 0, &dev) == 0 && dev.state == HCN_MUSIC_DEV_IDLE);
    CHECK(hcn_music_device_get(h, 1, &dev) == HCN_MUSIC_ENOENT);
    fake_set_device(0, 0, 0, 0);
    CHECK(hcn_music_device_get(h, 0, &dev) == HCN_MUSIC_ENOENT);
    dev.size = 3;
    CHECK(hcn_music_device_get(h, 0, &dev) == HCN_MUSIC_EINVAL);

    hcn_music_close(h);
}

static void test_close_from_callback(void)
{
    int err;

    fake_reset();
    clear_events();
    __atomic_store_n(&g_h, open_default(&err), __ATOMIC_RELEASE);
    CHECK(g_h != NULL);
    CLOSE_EV_SET(HCN_MUSIC_EV_TRACK);
    fake_emit(APP_EVENT_TRACK_CHANGED, 1);
    CHECK(wait_events(1, 2000));
    CLOSE_EV_SET(-1);
    CHECK(fake.deinit_calls == 0);
    CHECK(hcn_music_pause(g_h) == 0);
    hcn_music_close(g_h);
    CHECK(fake.deinit_calls == 1);
    g_h = NULL;
}

static void test_stubs(void)
{
    int err;
    hcn_music_t *h;
    hcn_music_query_t *q = (hcn_music_query_t *)1;
    hcn_music_track_t t;
    uint8_t *data = (uint8_t *)1;
    size_t sz = 9;
    const char *mime = "x";
    int32_t id;

    fake_reset();
    h = open_default(&err);
    CHECK(h != NULL);
    CHECK(hcn_music_query_open(h, HCN_MUSIC_SCOPE_ALL, NULL, HCN_MUSIC_DEVICE_ANY, 0, &q) == HCN_MUSIC_ENOTSUP && q == NULL);
    CHECK(hcn_music_group_count(h, HCN_MUSIC_GROUP_ALBUM, 0) == HCN_MUSIC_ENOTSUP);
    CHECK(hcn_music_set_queue(h, NULL) == HCN_MUSIC_ENOTSUP);
    CHECK(hcn_music_play_query(h, NULL, 0) == HCN_MUSIC_ENOTSUP);
    CHECK(hcn_music_favorite_set(h, "/a", 1) == HCN_MUSIC_ENOTSUP);
    CHECK(hcn_music_favorite_get(h, "/a") == HCN_MUSIC_ENOTSUP);
    CHECK(hcn_music_device_attach(h, "/mnt/x", "x", &id) == HCN_MUSIC_ENOTSUP);
    CHECK(hcn_music_device_detach(h, 0) == HCN_MUSIC_ENOTSUP);
    CHECK(hcn_music_scan_cancel(h, 0) == HCN_MUSIC_ENOTSUP);
    CHECK(hcn_music_read_tags("/a", &t) == HCN_MUSIC_ENOTSUP);
    CHECK(hcn_music_get_art("/a", &data, &sz, &mime) == HCN_MUSIC_ENOTSUP && data == NULL && sz == 0 && mime == NULL);
    CHECK(hcn_music_lyrics_open("/a") == NULL);
    CHECK(hcn_music_query_count(NULL) == HCN_MUSIC_EINVAL);
    hcn_music_query_close(NULL);
    hcn_music_lyrics_close(NULL);
    hcn_music_free(NULL);
    hcn_music_close(h);
}

int main(void)
{
    test_open_close();
    test_events_and_threads();
    test_controls();
    test_status();
    test_close_from_callback();
    test_stubs();
    printf("hcn_music core: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
