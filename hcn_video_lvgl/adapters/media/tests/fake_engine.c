#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "fake_engine.h"

static fake_engine_t g;

fake_engine_t *fake_engine(void) { return &g; }

void fake_engine_reset(void)
{
    pthread_mutex_init(&g.m, NULL);
    pthread_mutex_lock(&g.m);
    memset((char *)&g + sizeof(pthread_mutex_t), 0, sizeof(g) - sizeof(pthread_mutex_t));
    g.duration_ms = 60000;
    g.backend = 1;
    pthread_mutex_unlock(&g.m);
}

static void emit_state(int s)
{
    mv_engine_state_fn fn;
    void *u;
    pthread_mutex_lock(&g.m);
    fn = g.state_fn;
    u = g.user;
    g.state = s;
    pthread_mutex_unlock(&g.m);
    if (fn) fn(s, u);
}

void fake_engine_emit_state(int s) { emit_state(s); }

void fake_engine_emit_reason(int r, int d)
{
    mv_engine_reason_fn fn;
    void *u;
    pthread_mutex_lock(&g.m);
    fn = g.reason_fn;
    u = g.user;
    pthread_mutex_unlock(&g.m);
    if (fn) fn(r, d, u);
}

const char *fake_engine_last_open(void)
{
    static char buf[512];
    pthread_mutex_lock(&g.m);
    snprintf(buf, sizeof(buf), "%s", g.open_log_n ? g.open_log[g.open_log_n - 1] : "");
    pthread_mutex_unlock(&g.m);
    return buf;
}

static void *f_create(void)
{
    g.create_calls++;
    return g.make_create_fail ? NULL : &g;
}

static void f_destroy(void *p) { (void)p; g.destroy_calls++; }

static void f_set_callbacks(void *p, mv_engine_state_fn sf, mv_engine_reason_fn rf, void *u)
{
    (void)p;
    pthread_mutex_lock(&g.m);
    g.state_fn = sf;
    g.reason_fn = rf;
    g.user = u;
    pthread_mutex_unlock(&g.m);
}

static int f_sink(void *p, media_video_frame_fn fn, void *u, int f, int w, int h)
{
    (void)p; (void)fn; (void)u; (void)f; (void)w; (void)h;
    g.sink_calls++;
    return 0;
}

static int f_window(void *p, int x, int y, int w, int h)
{
    (void)p;
    g.window_calls++;
    g.win[0] = x;
    g.win[1] = y;
    g.win[2] = w;
    g.win[3] = h;
    return 0;
}

static int f_audio(void *p, const char *d) { (void)p; (void)d; g.audio_calls++; return 0; }
static int f_show(void *p) { (void)p; g.show_calls++; return 0; }
static int f_hide(void *p) { (void)p; g.hide_calls++; return 0; }

static int f_open(void *p, const char *path)
{
    mv_engine_reason_fn rf;
    void *u;
    int reason;
    int fail;
    (void)p;
    if (g.open_delay_ms) usleep((useconds_t)g.open_delay_ms * 1000);
    pthread_mutex_lock(&g.m);
    g.open_calls++;
    if (g.open_log_n < FAKE_LOG_MAX) snprintf(g.open_log[g.open_log_n++], 512, "%s", path);
    fail = g.fail_substr[0] && strstr(path, g.fail_substr) != NULL;
    rf = g.reason_fn;
    u = g.user;
    reason = g.fail_reason;
    pthread_mutex_unlock(&g.m);
    if (fail) {
        if (rf) rf(reason, 0, u);
        return -1;
    }
    return 0;
}

static int f_play(void *p)
{
    (void)p;
    g.play_calls++;
    emit_state(MV_ENGINE_STATE_PLAYING);
    return 0;
}

static int f_pause(void *p)
{
    (void)p;
    g.pause_calls++;
    emit_state(MV_ENGINE_STATE_PAUSED);
    return 0;
}

static int f_resume(void *p)
{
    (void)p;
    g.resume_calls++;
    emit_state(MV_ENGINE_STATE_PLAYING);
    return 0;
}

static int f_stop(void *p)
{
    (void)p;
    g.stop_calls++;
    g.state = MV_ENGINE_STATE_STOPPED;
    return 0;
}

static int f_seek(void *p, int ms)
{
    (void)p;
    g.seek_calls++;
    g.last_seek = ms;
    g.position_ms = ms;
    return 0;
}

static int f_position(void *p) { (void)p; return g.position_ms; }
static int f_duration(void *p) { (void)p; return g.duration_ms; }
static int f_state(void *p) { (void)p; return g.state; }
static int f_backend(void *p) { (void)p; return g.backend; }

void fake_engine_vtable(media_video_engine_t *e)
{
    e->create = f_create;
    e->destroy = f_destroy;
    e->set_callbacks = f_set_callbacks;
    e->set_frame_callback = f_sink;
    e->set_window = f_window;
    e->set_audio_device = f_audio;
    e->show = f_show;
    e->hide = f_hide;
    e->open = f_open;
    e->play = f_play;
    e->pause = f_pause;
    e->resume = f_resume;
    e->stop = f_stop;
    e->seek = f_seek;
    e->position_ms = f_position;
    e->duration_ms = f_duration;
    e->state = f_state;
    e->backend = f_backend;
}
