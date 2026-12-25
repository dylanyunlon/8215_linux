#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

#include "../media_video_engine.h"
#include "video_player.h"

typedef struct {
    void *handle;
    VideoPlayer *(*create)(const VideoPlayerConfig *);
    void (*config_default)(VideoPlayerConfig *);
    void (*destroy)(VideoPlayer *);
    void (*set_state_cb)(VideoPlayer *, VideoStateCb, void *);
    void (*set_reason_cb)(VideoPlayer *, VideoReasonCb, void *);
    int (*set_frame_cb)(VideoPlayer *, VideoFrameCb, void *, int, int, int);
    int (*set_window)(VideoPlayer *, int, int, int, int);
    int (*set_audio_device)(VideoPlayer *, const char *);
    int (*show)(VideoPlayer *);
    int (*hide)(VideoPlayer *);
    int (*open)(VideoPlayer *, const char *);
    int (*play)(VideoPlayer *);
    int (*pause)(VideoPlayer *);
    int (*resume)(VideoPlayer *);
    int (*stop)(VideoPlayer *);
    int (*seek)(VideoPlayer *, int);
    int (*position)(VideoPlayer *);
    int (*duration)(VideoPlayer *);
    VideoState (*state)(VideoPlayer *);
    VideoBackend (*backend)(VideoPlayer *);
} lib_t;

typedef struct {
    VideoPlayer *player;
    mv_engine_state_fn state_fn;
    mv_engine_reason_fn reason_fn;
    void *user;
    media_video_frame_fn frame_fn;
    void *frame_user;
} wrap_t;

static lib_t lib;

static void state_tramp(VideoState s, void *u)
{
    wrap_t *w = (wrap_t *)u;
    if (w->state_fn) w->state_fn((int)s, w->user);
}

static void reason_tramp(VideoReason r, int detail, void *u)
{
    wrap_t *w = (wrap_t *)u;
    if (w->reason_fn) w->reason_fn((int)r, detail, w->user);
}

static void frame_tramp(const VideoFrame *f, void *u)
{
    wrap_t *w = (wrap_t *)u;
    if (w->frame_fn) w->frame_fn(f->data, f->width, f->height, f->stride, f->pix_fmt, f->pts_ms, w->frame_user);
}

static void *e_create(void)
{
    wrap_t *w = (wrap_t *)calloc(1, sizeof(*w));
    VideoPlayerConfig cfg;
    if (!w) return NULL;
    lib.config_default(&cfg);
    w->player = lib.create(&cfg);
    if (!w->player) {
        free(w);
        return NULL;
    }
    return w;
}

static void e_destroy(void *p)
{
    wrap_t *w = (wrap_t *)p;
    if (!w) return;
    lib.destroy(w->player);
    free(w);
}

static void e_set_callbacks(void *p, mv_engine_state_fn sf, mv_engine_reason_fn rf, void *user)
{
    wrap_t *w = (wrap_t *)p;
    w->state_fn = sf;
    w->reason_fn = rf;
    w->user = user;
    lib.set_state_cb(w->player, state_tramp, w);
    lib.set_reason_cb(w->player, reason_tramp, w);
}

static int e_set_frame_callback(void *p, media_video_frame_fn fn, void *user, int fmt, int mw, int mh)
{
    wrap_t *w = (wrap_t *)p;
    w->frame_fn = fn;
    w->frame_user = user;
    return lib.set_frame_cb(w->player, fn ? frame_tramp : NULL, w, fmt, mw, mh);
}

#define W(p) (((wrap_t *)(p))->player)

static int e_set_window(void *p, int x, int y, int w, int h) { return lib.set_window(W(p), x, y, w, h); }
static int e_set_audio_device(void *p, const char *d) { return lib.set_audio_device(W(p), d); }
static int e_show(void *p) { return lib.show(W(p)); }
static int e_hide(void *p) { return lib.hide(W(p)); }
static int e_open(void *p, const char *path) { return lib.open(W(p), path); }
static int e_play(void *p) { return lib.play(W(p)); }
static int e_pause(void *p) { return lib.pause(W(p)); }
static int e_resume(void *p) { return lib.resume(W(p)); }
static int e_stop(void *p) { return lib.stop(W(p)); }
static int e_seek(void *p, int ms) { return lib.seek(W(p), ms); }
static int e_position(void *p) { return lib.position(W(p)); }
static int e_duration(void *p) { return lib.duration(W(p)); }
static int e_state(void *p) { return (int)lib.state(W(p)); }
static int e_backend(void *p) { return (int)lib.backend(W(p)); }

#define SYM(field, name) do { *(void **)(&lib.field) = dlsym(lib.handle, name); if (!lib.field) goto fail; } while (0)

int media_video_engine_load(media_video_engine_t *engine)
{
    if (lib.handle) goto ready;
    lib.handle = dlopen("libvideoplayer.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib.handle) lib.handle = dlopen("/usr/lib/hcn_application/libvideoplayer.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib.handle) return -1;
    SYM(create, "video_player_create");
    SYM(config_default, "video_player_config_default");
    SYM(destroy, "video_player_destroy");
    SYM(set_state_cb, "video_player_set_state_callback");
    SYM(set_reason_cb, "video_player_set_reason_callback");
    SYM(set_frame_cb, "video_player_set_frame_callback");
    SYM(set_window, "video_player_set_window");
    SYM(set_audio_device, "video_player_set_audio_device");
    SYM(show, "video_player_show");
    SYM(hide, "video_player_hide");
    SYM(open, "video_player_open");
    SYM(play, "video_player_play");
    SYM(pause, "video_player_pause");
    SYM(resume, "video_player_resume");
    SYM(stop, "video_player_stop");
    SYM(seek, "video_player_seek");
    SYM(position, "video_player_get_position_ms");
    SYM(duration, "video_player_get_duration_ms");
    SYM(state, "video_player_get_state");
    SYM(backend, "video_player_get_backend");
ready:
    engine->create = e_create;
    engine->destroy = e_destroy;
    engine->set_callbacks = e_set_callbacks;
    engine->set_frame_callback = e_set_frame_callback;
    engine->set_window = e_set_window;
    engine->set_audio_device = e_set_audio_device;
    engine->show = e_show;
    engine->hide = e_hide;
    engine->open = e_open;
    engine->play = e_play;
    engine->pause = e_pause;
    engine->resume = e_resume;
    engine->stop = e_stop;
    engine->seek = e_seek;
    engine->position_ms = e_position;
    engine->duration_ms = e_duration;
    engine->state = e_state;
    engine->backend = e_backend;
    return 0;
fail:
    dlclose(lib.handle);
    memset(&lib, 0, sizeof(lib));
    return -1;
}
