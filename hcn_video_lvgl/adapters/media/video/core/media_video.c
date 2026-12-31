#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../media_video_core.h"
#include "../media_video_playlist.h"
#include "../media_video_scan.h"

#define MV_QUEUE_MAX 48
#define MV_RESTRICT_DELAY_MS 600
#define MV_RELEASE_DELAY_MS 1000
#define MV_RESUME_SLOTS 16
#define MV_RESUME_MIN_MS 1000
#define MV_MISSING_RESCAN 3

typedef enum {
    CMD_PLAY_INDEX,
    CMD_PLAY_PATH,
    CMD_PLAY,
    CMD_PAUSE,
    CMD_RESUME,
    CMD_NEXT,
    CMD_PREV,
    CMD_STOP,
    CMD_SEEK,
    CMD_AUTO_NEXT,
    CMD_DESELECT,
    CMD_SELECT,
    CMD_WINDOW,
    CMD_AUDIO_DEVICE,
    CMD_FRAME_SINK,
    CMD_RESTRICT,
    CMD_REMOVAL,
    CMD_FAIL_NEXT
} cmd_kind_t;

typedef struct {
    char path[MEDIA_VIDEO_PATH_MAX];
    int ms;
    unsigned stamp;
} resume_slot_t;

typedef struct {
    cmd_kind_t kind;
    int a, b, c, d;
    char path[MEDIA_VIDEO_PATH_MAX];
    media_video_frame_fn frame_fn;
    void *frame_user;
} cmd_t;

struct mv_ctx {
    pthread_mutex_t m;
    pthread_cond_t cv;
    pthread_cond_t idle_cv;
    pthread_t worker;
    bool quit;
    bool busy;
    media_video_engine_t eng;
    void *player;
    media_video_platform_t plat;

    mv_list_t list;
    uint32_t revision;
    mv_playlist_t pl;
    char scan_root[MEDIA_VIDEO_PATH_MAX];
    pthread_t scan_thread;
    bool scan_started;
    bool scanning;
    volatile int cancel;
    int scan_gen;

    media_video_state_t state;
    int reason;
    int reason_detail;
    int skipped;
    int fail_streak;
    char path[MEDIA_VIDEO_PATH_MAX];
    char title[MEDIA_VIDEO_NAME_MAX];
    bool single;
    bool selected;
    bool audio_held;
    char resume_path[MEDIA_VIDEO_PATH_MAX];
    int resume_ms;
    resume_slot_t resume_tab[MV_RESUME_SLOTS];
    unsigned resume_stamp;

    bool driving_watch;
    bool can_watch;
    bool raw_can;
    long long raw_since;
    bool resume_after;
    bool pending_play;
    bool layer_visible;
    int epoch;

    cmd_t queue[MV_QUEUE_MAX];
    int qhead;
    int qcount;
    bool ended_flag;
    bool failed_flag;
    uint32_t reason_seq;
    int missing_streak;
    bool rescan_wanted;
};

static long long mv_now(mv_ctx_t *c)
{
    struct timespec ts;
    if (c->plat.now_ms) return c->plat.now_ms(c->plat.user);
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int enqueue(mv_ctx_t *c, const cmd_t *cmd, bool front)
{
    if (c->qcount >= MV_QUEUE_MAX) return -EBUSY;
    if (front) {
        c->qhead = (c->qhead + MV_QUEUE_MAX - 1) % MV_QUEUE_MAX;
        c->queue[c->qhead] = *cmd;
    } else {
        c->queue[(c->qhead + c->qcount) % MV_QUEUE_MAX] = *cmd;
    }
    c->qcount++;
    pthread_cond_signal(&c->cv);
    return 0;
}

static int post(mv_ctx_t *c, cmd_kind_t kind, int a, const char *path)
{
    cmd_t cmd;
    int rc;
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = kind;
    cmd.a = a;
    if (path) snprintf(cmd.path, sizeof(cmd.path), "%s", path);
    pthread_mutex_lock(&c->m);
    rc = enqueue(c, &cmd, false);
    pthread_mutex_unlock(&c->m);
    return rc;
}

static void title_from_path(const char *path, char *title, size_t cap)
{
    const char *slash = strrchr(path, '/');
    char *dot;
    snprintf(title, cap, "%.*s", (int)cap - 1, slash ? slash + 1 : path);
    dot = strrchr(title, '.');
    if (dot) *dot = '\0';
}

static int index_of_path(mv_ctx_t *c, const char *path)
{
    int i;
    for (i = 0; i < c->list.count; i++)
        if (strcmp(c->list.items[i].path, path) == 0) return i;
    return -1;
}

static resume_slot_t *resume_find(mv_ctx_t *c, const char *path)
{
    int i;
    if (!path || !path[0]) return NULL;
    for (i = 0; i < MV_RESUME_SLOTS; i++)
        if (c->resume_tab[i].path[0] && strcmp(c->resume_tab[i].path, path) == 0) return &c->resume_tab[i];
    return NULL;
}

static void resume_forget(mv_ctx_t *c, const char *path)
{
    resume_slot_t *r = resume_find(c, path);
    if (r) memset(r, 0, sizeof(*r));
}

static void resume_put(mv_ctx_t *c, const char *path, int ms, int dur)
{
    resume_slot_t *r;
    int i;
    if (!path || !path[0]) return;
    if (ms <= MV_RESUME_MIN_MS || (dur > 0 && ms >= dur - MV_RESUME_MIN_MS)) {
        resume_forget(c, path);
        return;
    }
    r = resume_find(c, path);
    if (!r) {
        r = &c->resume_tab[0];
        for (i = 0; i < MV_RESUME_SLOTS; i++) {
            if (!c->resume_tab[i].path[0]) {
                r = &c->resume_tab[i];
                break;
            }
            if (c->resume_tab[i].stamp < r->stamp) r = &c->resume_tab[i];
        }
        snprintf(r->path, sizeof(r->path), "%s", path);
    }
    r->ms = ms;
    r->stamp = ++c->resume_stamp;
}

static int resume_take(mv_ctx_t *c, const char *path)
{
    resume_slot_t *r = resume_find(c, path);
    int ms = 0;
    if (r) {
        ms = r->ms;
        memset(r, 0, sizeof(*r));
    }
    return ms;
}

static void engine_state_cb(int state, void *user)
{
    mv_ctx_t *c = (mv_ctx_t *)user;
    pthread_mutex_lock(&c->m);
    switch (state) {
    case MV_ENGINE_STATE_PLAYING:
        if (c->state == MEDIA_VIDEO_STATE_OPENING || c->state == MEDIA_VIDEO_STATE_PAUSED ||
            c->state == MEDIA_VIDEO_STATE_PLAYING)
            c->state = MEDIA_VIDEO_STATE_PLAYING;
        break;
    case MV_ENGINE_STATE_PAUSED:
        if (c->state == MEDIA_VIDEO_STATE_PLAYING) c->state = MEDIA_VIDEO_STATE_PAUSED;
        break;
    case MV_ENGINE_STATE_ENDED:
        if (c->state == MEDIA_VIDEO_STATE_PLAYING || c->state == MEDIA_VIDEO_STATE_PAUSED) {
            resume_forget(c, c->path);
            c->state = MEDIA_VIDEO_STATE_STOPPED;
            c->ended_flag = true;
            pthread_cond_signal(&c->cv);
        }
        break;
    case MV_ENGINE_STATE_ERROR:
        if (c->state == MEDIA_VIDEO_STATE_PLAYING || c->state == MEDIA_VIDEO_STATE_PAUSED) {
            c->state = MEDIA_VIDEO_STATE_ERROR;
            c->failed_flag = true;
            pthread_cond_signal(&c->cv);
        } else if (c->state != MEDIA_VIDEO_STATE_IDLE && c->state != MEDIA_VIDEO_STATE_STOPPED) {
            c->state = MEDIA_VIDEO_STATE_ERROR;
        }
        break;
    default:
        break;
    }
    pthread_mutex_unlock(&c->m);
}

static void engine_reason_cb(int reason, int detail, void *user)
{
    mv_ctx_t *c = (mv_ctx_t *)user;
    pthread_mutex_lock(&c->m);
    c->reason = reason;
    c->reason_detail = detail;
    if (reason) c->reason_seq++;
    pthread_mutex_unlock(&c->m);
}

static void save_resume(mv_ctx_t *c)
{
    int pos = 0;
    int dur = 0;
    void *pl = c->player;
    if (c->state != MEDIA_VIDEO_STATE_PLAYING && c->state != MEDIA_VIDEO_STATE_PAUSED) return;
    pos = c->eng.position_ms(pl);
    dur = c->eng.duration_ms(pl);
    snprintf(c->resume_path, sizeof(c->resume_path), "%s", c->path);
    c->resume_ms = pos;
    resume_put(c, c->path, pos, dur);
}

static void set_layer(mv_ctx_t *c, bool visible)
{
    void *pl = c->player;
    if (c->layer_visible == visible) return;
    c->layer_visible = visible;
    pthread_mutex_unlock(&c->m);
    if (visible) c->eng.show(pl);
    else c->eng.hide(pl);
    pthread_mutex_lock(&c->m);
}

static int start_playback(mv_ctx_t *c, const char *path, int list_index)
{
    void *pl = c->player;
    int rc;
    int prc = -1;
    int resume_ms = 0;
    int ep;
    if (strcmp(c->path, path) != 0) save_resume(c);
    c->pending_play = false;
    c->resume_after = false;
    title_from_path(path, c->title, sizeof(c->title));
    c->single = list_index < 0;
    if (list_index >= 0) mv_playlist_select(&c->pl, list_index);
    snprintf(c->path, sizeof(c->path), "%s", path);
    resume_ms = resume_take(c, path);
    if (c->resume_ms > MV_RESUME_MIN_MS && strcmp(c->resume_path, path) == 0) resume_ms = c->resume_ms;
    c->resume_ms = 0;
    c->resume_path[0] = '\0';
    c->state = MEDIA_VIDEO_STATE_OPENING;
    c->reason = 0;
    c->reason_detail = 0;
    if (access(path, F_OK) != 0) {
        c->state = MEDIA_VIDEO_STATE_ERROR;
        c->reason = 1;
        c->reason_seq++;
        if (++c->missing_streak >= MV_MISSING_RESCAN && !c->single) {
            c->missing_streak = 0;
            c->rescan_wanted = true;
        }
        set_layer(c, false);
        return -1;
    }
    c->missing_streak = 0;
    ep = c->epoch;
    pthread_mutex_unlock(&c->m);
    rc = c->eng.open(pl, path);
    pthread_mutex_lock(&c->m);
    if (ep != c->epoch) return -2;
    if (rc == 0 && !c->can_watch) {
        c->pending_play = true;
        c->resume_ms = resume_ms;
        snprintf(c->resume_path, sizeof(c->resume_path), "%s", path);
        c->state = MEDIA_VIDEO_STATE_PAUSED;
        return 0;
    }
    if (rc == 0 && c->selected) set_layer(c, true);
    pthread_mutex_unlock(&c->m);
    if (rc == 0) prc = c->eng.play(pl);
    if (rc == 0 && prc == 0 && resume_ms > 0) c->eng.seek(pl, resume_ms);
    pthread_mutex_lock(&c->m);
    if (rc == 0 && prc == 0) {
        if (c->state == MEDIA_VIDEO_STATE_OPENING) c->state = MEDIA_VIDEO_STATE_PLAYING;
        c->fail_streak = 0;
        return 0;
    }
    c->state = MEDIA_VIDEO_STATE_ERROR;
    if (c->reason == 0) {
        c->reason = 1;
        c->reason_seq++;
    }
    set_layer(c, false);
    return -1;
}

static int play_with_skip(mv_ctx_t *c, int index)
{
    int tries;
    int count = c->list.count;
    for (tries = 0; tries < count; tries++) {
        int rc;
        if (index < 0 || index >= c->list.count) return -1;
        rc = start_playback(c, c->list.items[index].path, index);
        if (rc == 0) return 0;
        if (rc == -2) return -1;
        c->skipped++;
        c->fail_streak++;
        if (c->pl.repeat == MEDIA_VIDEO_REPEAT_ONE || c->fail_streak >= c->list.count) break;
        index = mv_playlist_next(&c->pl, false);
    }
    return -1;
}

static void do_stop_engine(mv_ctx_t *c)
{
    void *pl = c->player;
    pthread_mutex_unlock(&c->m);
    c->eng.stop(pl);
    pthread_mutex_lock(&c->m);
}

static void run_command(mv_ctx_t *c, cmd_t *cmd)
{
    void *pl = c->player;
    int idx;
    switch (cmd->kind) {
    case CMD_PLAY_INDEX:
        if (cmd->a >= 0 && cmd->a < c->list.count) {
            c->fail_streak = 0;
            play_with_skip(c, cmd->a);
        }
        break;
    case CMD_PLAY_PATH:
        c->fail_streak = 0;
        start_playback(c, cmd->path, -1);
        break;
    case CMD_PLAY:
        if (c->state == MEDIA_VIDEO_STATE_PAUSED) {
            pthread_mutex_unlock(&c->m);
            c->eng.resume(pl);
            pthread_mutex_lock(&c->m);
            if (c->state == MEDIA_VIDEO_STATE_PAUSED) c->state = MEDIA_VIDEO_STATE_PLAYING;
        } else if (c->state != MEDIA_VIDEO_STATE_PLAYING && c->state != MEDIA_VIDEO_STATE_OPENING) {
            if (c->single && c->path[0]) {
                char p[MEDIA_VIDEO_PATH_MAX];
                snprintf(p, sizeof(p), "%s", c->path);
                start_playback(c, p, -1);
            } else if (c->list.count > 0) {
                idx = c->pl.current >= 0 ? c->pl.current : 0;
                c->fail_streak = 0;
                play_with_skip(c, idx);
            }
        }
        break;
    case CMD_PAUSE:
        if (c->state == MEDIA_VIDEO_STATE_PLAYING) {
            c->state = MEDIA_VIDEO_STATE_PAUSED;
            pthread_mutex_unlock(&c->m);
            c->eng.pause(pl);
            pthread_mutex_lock(&c->m);
        }
        break;
    case CMD_RESUME:
        if (c->state == MEDIA_VIDEO_STATE_PAUSED) {
            pthread_mutex_unlock(&c->m);
            c->eng.resume(pl);
            pthread_mutex_lock(&c->m);
            if (c->state == MEDIA_VIDEO_STATE_PAUSED) c->state = MEDIA_VIDEO_STATE_PLAYING;
        }
        break;
    case CMD_NEXT:
    case CMD_AUTO_NEXT:
        if (c->single) {
            if (cmd->kind == CMD_AUTO_NEXT && c->pl.repeat == MEDIA_VIDEO_REPEAT_ONE && c->path[0]) {
                char p[MEDIA_VIDEO_PATH_MAX];
                snprintf(p, sizeof(p), "%s", c->path);
                start_playback(c, p, -1);
            } else if (cmd->kind == CMD_AUTO_NEXT) {
                c->state = MEDIA_VIDEO_STATE_STOPPED;
            }
            break;
        }
        idx = mv_playlist_next(&c->pl, cmd->kind == CMD_AUTO_NEXT);
        if (idx >= 0) {
            c->fail_streak = 0;
            play_with_skip(c, idx);
        } else {
            c->state = MEDIA_VIDEO_STATE_STOPPED;
        }
        break;
    case CMD_PREV:
        if (c->single || c->list.count <= 0) break;
        idx = mv_playlist_prev(&c->pl);
        if (idx >= 0) {
            c->fail_streak = 0;
            play_with_skip(c, idx);
        }
        break;
    case CMD_STOP:
        save_resume(c);
        c->state = MEDIA_VIDEO_STATE_STOPPED;
        do_stop_engine(c);
        set_layer(c, false);
        break;
    case CMD_DESELECT:
        save_resume(c);
        c->selected = false;
        if (c->state == MEDIA_VIDEO_STATE_PLAYING || c->state == MEDIA_VIDEO_STATE_PAUSED ||
            c->state == MEDIA_VIDEO_STATE_OPENING)
            c->state = MEDIA_VIDEO_STATE_STOPPED;
        pthread_mutex_unlock(&c->m);
        c->eng.stop(pl);
        pthread_mutex_lock(&c->m);
        set_layer(c, false);
        pthread_mutex_unlock(&c->m);
        if (c->plat.audio_release) c->plat.audio_release(c->plat.user);
        pthread_mutex_lock(&c->m);
        c->audio_held = false;
        break;
    case CMD_REMOVAL:
        pthread_mutex_unlock(&c->m);
        c->eng.stop(pl);
        pthread_mutex_lock(&c->m);
        c->state = MEDIA_VIDEO_STATE_STOPPED;
        c->pending_play = false;
        c->resume_after = false;
        set_layer(c, false);
        break;
    case CMD_SELECT:
        if (c->can_watch) set_layer(c, true);
        break;
    case CMD_RESTRICT:
        if (cmd->a) {
            bool was_playing = c->state == MEDIA_VIDEO_STATE_PLAYING;
            if (was_playing) {
                c->state = MEDIA_VIDEO_STATE_PAUSED;
                c->resume_after = true;
            }
            pthread_mutex_unlock(&c->m);
            if (was_playing) c->eng.pause(pl);
            pthread_mutex_lock(&c->m);
            set_layer(c, false);
        } else {
            bool do_resume = c->resume_after && c->state == MEDIA_VIDEO_STATE_PAUSED;
            bool do_play = c->pending_play;
            bool show = c->selected;
            int seek_to = 0;
            c->resume_after = false;
            c->pending_play = false;
            if (do_play && c->resume_ms > 1000 && strcmp(c->resume_path, c->path) == 0) seek_to = c->resume_ms;
            if (do_play) {
                c->resume_ms = 0;
                c->resume_path[0] = '\0';
            }
            if (show) set_layer(c, true);
            pthread_mutex_unlock(&c->m);
            if (do_play) {
                if (c->eng.play(pl) == 0 && seek_to > 0) c->eng.seek(pl, seek_to);
            } else if (do_resume) {
                c->eng.resume(pl);
            }
            pthread_mutex_lock(&c->m);
            if ((do_play || do_resume) && c->state == MEDIA_VIDEO_STATE_PAUSED) c->state = MEDIA_VIDEO_STATE_PLAYING;
        }
        break;
    case CMD_SEEK:
        if (c->state == MEDIA_VIDEO_STATE_PLAYING || c->state == MEDIA_VIDEO_STATE_PAUSED) {
            pthread_mutex_unlock(&c->m);
            c->eng.seek(pl, cmd->a);
            pthread_mutex_lock(&c->m);
        }
        break;
    case CMD_WINDOW:
        pthread_mutex_unlock(&c->m);
        c->eng.set_window(pl, cmd->a, cmd->b, cmd->c, cmd->d);
        pthread_mutex_lock(&c->m);
        break;
    case CMD_AUDIO_DEVICE:
        pthread_mutex_unlock(&c->m);
        c->eng.set_audio_device(pl, cmd->path);
        pthread_mutex_lock(&c->m);
        break;
    case CMD_FAIL_NEXT:
        if (c->state != MEDIA_VIDEO_STATE_ERROR) break;
        c->skipped++;
        c->fail_streak++;
        do_stop_engine(c);
        if (c->state != MEDIA_VIDEO_STATE_ERROR) break;
        if (c->single || c->list.count <= 1 || c->pl.repeat == MEDIA_VIDEO_REPEAT_ONE ||
            c->fail_streak >= c->list.count) {
            set_layer(c, false);
            break;
        }
        idx = mv_playlist_next(&c->pl, false);
        if (idx >= 0) play_with_skip(c, idx);
        break;
    case CMD_FRAME_SINK:
        pthread_mutex_unlock(&c->m);
        c->eng.set_frame_callback(pl, cmd->frame_fn, cmd->frame_user, cmd->a, cmd->b, cmd->c);
        pthread_mutex_lock(&c->m);
        break;
    }
}

static void *worker_main(void *arg)
{
    mv_ctx_t *c = (mv_ctx_t *)arg;
    pthread_mutex_lock(&c->m);
    while (!c->quit) {
        cmd_t cmd;
        if (c->qcount == 0 && !c->ended_flag && !c->failed_flag) {
            c->busy = false;
            pthread_cond_broadcast(&c->idle_cv);
            pthread_cond_wait(&c->cv, &c->m);
            continue;
        }
        c->busy = true;
        if (c->qcount > 0) {
            cmd = c->queue[c->qhead];
            c->qhead = (c->qhead + 1) % MV_QUEUE_MAX;
            c->qcount--;
        } else if (c->ended_flag) {
            memset(&cmd, 0, sizeof(cmd));
            cmd.kind = CMD_AUTO_NEXT;
            c->ended_flag = false;
        } else {
            memset(&cmd, 0, sizeof(cmd));
            cmd.kind = CMD_FAIL_NEXT;
            c->failed_flag = false;
        }
        run_command(c, &cmd);
    }
    c->busy = false;
    pthread_cond_broadcast(&c->idle_cv);
    pthread_mutex_unlock(&c->m);
    return NULL;
}

mv_ctx_t *mv_ctx_create(const media_video_engine_t *engine, const media_video_platform_t *platform)
{
    mv_ctx_t *c = (mv_ctx_t *)calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->eng = *engine;
    if (platform) c->plat = *platform;
    c->player = c->eng.create();
    if (!c->player) {
        free(c);
        errno = ENOTSUP;
        return NULL;
    }
    pthread_mutex_init(&c->m, NULL);
    pthread_cond_init(&c->cv, NULL);
    pthread_cond_init(&c->idle_cv, NULL);
    mv_list_init(&c->list);
    mv_playlist_init(&c->pl, (unsigned)time(NULL));
    mv_playlist_reset(&c->pl, 0, -1);
    c->state = MEDIA_VIDEO_STATE_IDLE;
    c->can_watch = true;
    c->raw_can = true;
    c->eng.set_callbacks(c->player, engine_state_cb, engine_reason_cb, c);
    pthread_create(&c->worker, NULL, worker_main, c);
    return c;
}

void mv_ctx_destroy(mv_ctx_t *c)
{
    if (!c) return;
    pthread_mutex_lock(&c->m);
    __atomic_store_n(&c->cancel, 1, __ATOMIC_RELAXED);
    pthread_mutex_unlock(&c->m);
    if (c->scan_started) pthread_join(c->scan_thread, NULL);
    pthread_mutex_lock(&c->m);
    c->quit = true;
    pthread_cond_signal(&c->cv);
    pthread_mutex_unlock(&c->m);
    pthread_join(c->worker, NULL);
    c->eng.set_callbacks(c->player, NULL, NULL, NULL);
    c->eng.stop(c->player);
    if (c->audio_held && c->plat.audio_release) c->plat.audio_release(c->plat.user);
    c->eng.destroy(c->player);
    mv_list_free(&c->list);
    mv_playlist_free(&c->pl);
    pthread_mutex_destroy(&c->m);
    pthread_cond_destroy(&c->cv);
    pthread_cond_destroy(&c->idle_cv);
    free(c);
}

bool mv_ctx_wait_idle(mv_ctx_t *c, int timeout_ms)
{
    struct timespec dl;
    bool idle;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += timeout_ms / 1000;
    dl.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (dl.tv_nsec >= 1000000000L) {
        dl.tv_sec++;
        dl.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&c->m);
    while ((c->qcount > 0 || c->busy || c->ended_flag || c->failed_flag) &&
           pthread_cond_timedwait(&c->idle_cv, &c->m, &dl) == 0)
        ;
    idle = !(c->qcount > 0 || c->busy || c->ended_flag || c->failed_flag);
    pthread_mutex_unlock(&c->m);
    return idle;
}

void mv_ctx_set_platform(mv_ctx_t *c, const media_video_platform_t *platform)
{
    pthread_mutex_lock(&c->m);
    memset(&c->plat, 0, sizeof(c->plat));
    if (platform) c->plat = *platform;
    pthread_mutex_unlock(&c->m);
}

int mv_ctx_set_frame_sink(mv_ctx_t *c, media_video_frame_fn fn, void *user, int pix_fmt, int max_width,
                          int max_height)
{
    cmd_t cmd;
    int rc;
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = CMD_FRAME_SINK;
    cmd.frame_fn = fn;
    cmd.frame_user = user;
    cmd.a = pix_fmt;
    cmd.b = max_width;
    cmd.c = max_height;
    pthread_mutex_lock(&c->m);
    rc = enqueue(c, &cmd, false);
    pthread_mutex_unlock(&c->m);
    return rc;
}

int mv_ctx_set_window(mv_ctx_t *c, int x, int y, int w, int h)
{
    cmd_t cmd;
    int rc;
    if (w <= 0 || h <= 0) return -EINVAL;
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = CMD_WINDOW;
    cmd.a = x;
    cmd.b = y;
    cmd.c = w;
    cmd.d = h;
    pthread_mutex_lock(&c->m);
    rc = enqueue(c, &cmd, false);
    pthread_mutex_unlock(&c->m);
    return rc;
}

int mv_ctx_set_audio_device(mv_ctx_t *c, const char *device)
{
    return post(c, CMD_AUDIO_DEVICE, 0, device ? device : "");
}

int mv_ctx_set_scan_root(mv_ctx_t *c, const char *path)
{
    if (!path) return -EINVAL;
    pthread_mutex_lock(&c->m);
    snprintf(c->scan_root, sizeof(c->scan_root), "%s", path);
    pthread_mutex_unlock(&c->m);
    return 0;
}

typedef struct {
    mv_ctx_t *c;
    char root[MEDIA_VIDEO_PATH_MAX];
    int gen;
} scan_job_t;

static void *scan_main(void *arg)
{
    scan_job_t *job = (scan_job_t *)arg;
    mv_ctx_t *c = job->c;
    mv_list_t tmp;
    int rc;
    mv_list_init(&tmp);
    rc = mv_scan_directory(&tmp, job->root, &c->cancel);
    pthread_mutex_lock(&c->m);
    if (job->gen == c->scan_gen && rc != -ECANCELED) {
        int cur = c->single || c->path[0] == '\0' ? -1 : -2;
        mv_list_free(&c->list);
        c->list = tmp;
        c->revision++;
        if (cur == -2) cur = index_of_path(c, c->path);
        mv_playlist_reset(&c->pl, c->list.count, cur);
    } else {
        mv_list_free(&tmp);
    }
    c->scanning = false;
    pthread_mutex_unlock(&c->m);
    free(job);
    return NULL;
}

int mv_ctx_rescan(mv_ctx_t *c)
{
    scan_job_t *job;
    pthread_mutex_lock(&c->m);
    if (c->scan_root[0] == '\0') {
        pthread_mutex_unlock(&c->m);
        return -ENOENT;
    }
    __atomic_store_n(&c->cancel, 1, __ATOMIC_RELAXED);
    pthread_mutex_unlock(&c->m);
    if (c->scan_started) pthread_join(c->scan_thread, NULL);
    job = (scan_job_t *)calloc(1, sizeof(*job));
    if (!job) return -ENOMEM;
    pthread_mutex_lock(&c->m);
    __atomic_store_n(&c->cancel, 0, __ATOMIC_RELAXED);
    c->scan_gen++;
    job->c = c;
    job->gen = c->scan_gen;
    snprintf(job->root, sizeof(job->root), "%s", c->scan_root);
    c->scanning = true;
    pthread_mutex_unlock(&c->m);
    if (pthread_create(&c->scan_thread, NULL, scan_main, job) != 0) {
        pthread_mutex_lock(&c->m);
        c->scanning = false;
        c->scan_started = false;
        pthread_mutex_unlock(&c->m);
        free(job);
        return -EAGAIN;
    }
    c->scan_started = true;
    return 0;
}

int mv_ctx_get_items(mv_ctx_t *c, int first, media_video_item_t *items, int capacity, uint32_t *revision)
{
    int n;
    if (first < 0 || capacity < 0 || (capacity > 0 && !items)) return -EINVAL;
    pthread_mutex_lock(&c->m);
    if (revision) *revision = c->revision;
    n = c->list.count - first;
    if (n < 0) n = 0;
    if (n > capacity) n = capacity;
    if (n > 0) memcpy(items, c->list.items + first, (size_t)n * sizeof(*items));
    pthread_mutex_unlock(&c->m);
    return n;
}

int mv_ctx_get_folders(mv_ctx_t *c, int first, char (*names)[MEDIA_VIDEO_NAME_MAX], int capacity,
                       uint32_t *revision)
{
    int n;
    if (first < 0 || capacity < 0 || (capacity > 0 && !names)) return -EINVAL;
    pthread_mutex_lock(&c->m);
    if (revision) *revision = c->revision;
    n = mv_list_folders(&c->list, first, names, capacity);
    pthread_mutex_unlock(&c->m);
    return n;
}

int mv_ctx_play_index(mv_ctx_t *c, int index, uint32_t revision)
{
    int rc;
    pthread_mutex_lock(&c->m);
    if (!c->can_watch) rc = -EACCES;
    else if (revision != c->revision) rc = -EAGAIN;
    else if (index < 0 || index >= c->list.count) rc = -ENOENT;
    else {
        cmd_t cmd;
        memset(&cmd, 0, sizeof(cmd));
        cmd.kind = CMD_PLAY_INDEX;
        cmd.a = index;
        rc = enqueue(c, &cmd, false);
    }
    pthread_mutex_unlock(&c->m);
    return rc;
}

static int post_watched(mv_ctx_t *c, cmd_kind_t kind, int a, const char *path)
{
    bool ok;
    pthread_mutex_lock(&c->m);
    ok = c->can_watch;
    pthread_mutex_unlock(&c->m);
    if (!ok) return -EACCES;
    return post(c, kind, a, path);
}

int mv_ctx_play_path(mv_ctx_t *c, const char *path)
{
    if (!path || !*path || strlen(path) >= MEDIA_VIDEO_PATH_MAX) return -EINVAL;
    return post_watched(c, CMD_PLAY_PATH, 0, path);
}

int mv_ctx_play(mv_ctx_t *c) { return post_watched(c, CMD_PLAY, 0, NULL); }
int mv_ctx_pause(mv_ctx_t *c) { return post(c, CMD_PAUSE, 0, NULL); }
int mv_ctx_next(mv_ctx_t *c) { return post_watched(c, CMD_NEXT, 0, NULL); }
int mv_ctx_previous(mv_ctx_t *c) { return post_watched(c, CMD_PREV, 0, NULL); }
int mv_ctx_stop(mv_ctx_t *c) { return post(c, CMD_STOP, 0, NULL); }

int mv_ctx_play_pause(mv_ctx_t *c)
{
    media_video_state_t s;
    pthread_mutex_lock(&c->m);
    s = c->state;
    pthread_mutex_unlock(&c->m);
    if (s == MEDIA_VIDEO_STATE_PLAYING || s == MEDIA_VIDEO_STATE_OPENING) return mv_ctx_pause(c);
    return mv_ctx_play(c);
}

int mv_ctx_seek(mv_ctx_t *c, int position_ms)
{
    int dur;
    if (position_ms < 0) return -EINVAL;
    pthread_mutex_lock(&c->m);
    dur = (c->state == MEDIA_VIDEO_STATE_PLAYING || c->state == MEDIA_VIDEO_STATE_PAUSED)
              ? c->eng.duration_ms(c->player) : 0;
    pthread_mutex_unlock(&c->m);
    if (dur > 0 && position_ms > dur) return -EINVAL;
    return post(c, CMD_SEEK, position_ms, NULL);
}

int mv_ctx_set_repeat(mv_ctx_t *c, media_video_repeat_t repeat)
{
    if ((int)repeat < 0 || (int)repeat > (int)MEDIA_VIDEO_REPEAT_RANDOM) return -EINVAL;
    pthread_mutex_lock(&c->m);
    mv_playlist_set_repeat(&c->pl, repeat);
    pthread_mutex_unlock(&c->m);
    return 0;
}

int mv_ctx_select(mv_ctx_t *c, bool active)
{
    int rc = 0;
    if (!active) {
        pthread_mutex_lock(&c->m);
        c->selected = false;
        pthread_mutex_unlock(&c->m);
        return post(c, CMD_DESELECT, 0, NULL);
    }
    if (c->plat.audio_acquire) rc = c->plat.audio_acquire(c->plat.user);
    if (rc != 0) return rc;
    pthread_mutex_lock(&c->m);
    c->selected = true;
    c->audio_held = true;
    pthread_mutex_unlock(&c->m);
    return post(c, CMD_SELECT, 0, NULL);
}

static void apply_watch_locked(mv_ctx_t *c, bool can)
{
    cmd_t cmd;
    if (c->can_watch == can) return;
    c->can_watch = can;
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = CMD_RESTRICT;
    cmd.a = can ? 0 : 1;
    enqueue(c, &cmd, false);
}

static bool parked_now(mv_ctx_t *c)
{
    return c->plat.is_parked ? c->plat.is_parked(c->plat.user) != 0 : true;
}

void mv_ctx_poll(mv_ctx_t *c)
{
    bool parked = parked_now(c);
    long long now = mv_now(c);
    pthread_mutex_lock(&c->m);
    bool raw = parked || c->driving_watch;
    if (raw != c->raw_can) {
        c->raw_can = raw;
        c->raw_since = now;
    }
    if (c->raw_can != c->can_watch &&
        now - c->raw_since >= (c->raw_can ? MV_RELEASE_DELAY_MS : MV_RESTRICT_DELAY_MS))
        apply_watch_locked(c, c->raw_can);
    bool rescan = c->rescan_wanted;
    c->rescan_wanted = false;
    pthread_mutex_unlock(&c->m);
    if (rescan) mv_ctx_rescan(c);
}

void mv_ctx_set_driving_watch(mv_ctx_t *c, bool enabled)
{
    bool parked = parked_now(c);
    pthread_mutex_lock(&c->m);
    c->driving_watch = enabled;
    c->raw_can = parked || enabled;
    c->raw_since = mv_now(c);
    apply_watch_locked(c, c->raw_can);
    pthread_mutex_unlock(&c->m);
}

static void remove_under_locked(mv_ctx_t *c, const char *mp)
{
    int i;
    int kept = 0;
    int removed = 0;
    char current[MEDIA_VIDEO_PATH_MAX];
    int cur_index;
    snprintf(current, sizeof(current), "%s", c->path);
    for (i = 0; i < c->list.count; i++) {
        if (mv_path_under(c->list.items[i].path, mp)) {
            removed++;
            continue;
        }
        if (kept != i) c->list.items[kept] = c->list.items[i];
        kept++;
    }
    if (removed == 0) return;
    c->list.count = kept;
    c->revision++;
    cur_index = (!c->single && current[0] && !mv_path_under(current, mp)) ? index_of_path(c, current) : -1;
    mv_playlist_reset(&c->pl, c->list.count, cur_index);
}

void mv_ctx_storage_event(mv_ctx_t *c, bool mounted, const char *mount_point)
{
    bool rescan = false;
    cmd_t cmd;
    if (!mount_point || !*mount_point) return;
    pthread_mutex_lock(&c->m);
    if (mounted) {
        if (c->scan_root[0] == '\0') snprintf(c->scan_root, sizeof(c->scan_root), "%s", mount_point);
        rescan = mv_path_under(c->scan_root, mount_point) || mv_path_under(mount_point, c->scan_root);
        pthread_mutex_unlock(&c->m);
        if (rescan) mv_ctx_rescan(c);
        return;
    }
    if (c->scanning && c->scan_root[0] && mv_path_under(c->scan_root, mount_point)) {
        __atomic_store_n(&c->cancel, 1, __ATOMIC_RELAXED);
        c->scan_gen++;
    }
    {
        bool current_gone = c->path[0] && mv_path_under(c->path, mount_point);
        remove_under_locked(c, mount_point);
        if (c->resume_path[0] && mv_path_under(c->resume_path, mount_point)) {
            c->resume_path[0] = '\0';
            c->resume_ms = 0;
        }
        if (current_gone) {
            c->epoch++;
            c->state = MEDIA_VIDEO_STATE_STOPPED;
            c->path[0] = '\0';
            c->title[0] = '\0';
            c->single = false;
            c->reason = 0;
            c->reason_detail = 0;
            c->pending_play = false;
            c->resume_after = false;
            memset(&cmd, 0, sizeof(cmd));
            cmd.kind = CMD_REMOVAL;
            enqueue(c, &cmd, true);
        }
    }
    pthread_mutex_unlock(&c->m);
}

void mv_ctx_get_snapshot(mv_ctx_t *c, media_video_snapshot_t *s)
{
    memset(s, 0, sizeof(*s));
    pthread_mutex_lock(&c->m);
    s->state = c->state;
    s->index = c->single ? -1 : c->pl.current;
    s->count = c->list.count;
    s->repeat = c->pl.repeat;
    s->scanning = c->scanning;
    s->can_watch = c->can_watch;
    s->restricted = !c->can_watch;
    s->single = c->single;
    s->reason = c->reason;
    s->reason_detail = c->reason_detail;
    s->skipped = c->skipped;
    s->revision = c->revision;
    s->reason_seq = c->reason_seq;
    snprintf(s->path, sizeof(s->path), "%s", c->path);
    snprintf(s->title, sizeof(s->title), "%s", c->title);
    if (c->state == MEDIA_VIDEO_STATE_PLAYING || c->state == MEDIA_VIDEO_STATE_PAUSED) {
        s->position_ms = c->eng.position_ms(c->player);
        s->duration_ms = c->eng.duration_ms(c->player);
        s->backend = c->eng.backend(c->player);
    }
    pthread_mutex_unlock(&c->m);
}
