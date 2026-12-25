#include <stddef.h>

#include "../media_video_engine.h"

void media_video_engine_stub(media_video_engine_t *engine);

static void *s_create(void) { return NULL; }
static void s_destroy(void *p) { (void)p; }
static void s_set_callbacks(void *p, mv_engine_state_fn sf, mv_engine_reason_fn rf, void *u)
{
    (void)p;
    (void)sf;
    (void)rf;
    (void)u;
}
static int s_set_frame_callback(void *p, media_video_frame_fn fn, void *u, int f, int w, int h)
{
    (void)p;
    (void)fn;
    (void)u;
    (void)f;
    (void)w;
    (void)h;
    return -1;
}
static int s_set_window(void *p, int x, int y, int w, int h)
{
    (void)p;
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    return -1;
}
static int s_set_str(void *p, const char *s) { (void)p; (void)s; return -1; }
static int s_void(void *p) { (void)p; return -1; }
static int s_open(void *p, const char *path) { (void)p; (void)path; return -1; }
static int s_seek(void *p, int ms) { (void)p; (void)ms; return -1; }
static int s_zero(void *p) { (void)p; return 0; }

int media_video_engine_load(media_video_engine_t *e)
{
    media_video_engine_stub(e);
    return -1;
}

void media_video_engine_stub(media_video_engine_t *e)
{
    e->create = s_create;
    e->destroy = s_destroy;
    e->set_callbacks = s_set_callbacks;
    e->set_frame_callback = s_set_frame_callback;
    e->set_window = s_set_window;
    e->set_audio_device = s_set_str;
    e->show = s_void;
    e->hide = s_void;
    e->open = s_open;
    e->play = s_void;
    e->pause = s_void;
    e->resume = s_void;
    e->stop = s_void;
    e->seek = s_seek;
    e->position_ms = s_zero;
    e->duration_ms = s_zero;
    e->state = s_zero;
    e->backend = s_zero;
}
