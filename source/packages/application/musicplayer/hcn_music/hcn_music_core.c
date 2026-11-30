#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "hcn_music.h"
#include "compat/awtk.h"
#include "music_adapter.h"
#include "music_app.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

_Static_assert((int)HCN_MUSIC_MODE_SEQUENCE == (int)PLAY_MODE_SEQUENTIAL, "mode");
_Static_assert((int)HCN_MUSIC_MODE_LOOP_ALL == (int)PLAY_MODE_REPEAT_ALL, "mode");
_Static_assert((int)HCN_MUSIC_MODE_LOOP_ONE == (int)PLAY_MODE_REPEAT_ONE, "mode");
_Static_assert((int)HCN_MUSIC_MODE_SHUFFLE == (int)PLAY_MODE_SHUFFLE, "mode");

#define DISPATCH_PERIOD_NS (10 * 1000 * 1000)

struct hcn_music {
    hcn_music_event_cb_t cb;
    void *user;
    pthread_t th;
    int th_started;
    int run;
};

static struct hcn_music g_h;
static int g_open;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

static int is_handle(const hcn_music_t *h)
{
    return h == &g_h && __atomic_load_n(&g_open, __ATOMIC_ACQUIRE);
}

static int32_t map_state(PlayerState s)
{
    switch (s) {
    case PLAYER_STATE_IDLE:    return HCN_MUSIC_ST_IDLE;
    case PLAYER_STATE_PLAYING: return HCN_MUSIC_ST_PLAYING;
    case PLAYER_STATE_PAUSED:  return HCN_MUSIC_ST_PAUSED;
    default:                   return HCN_MUSIC_ST_STOPPED;
    }
}

static int map_event(music_app_event_t ev, int v, hcn_music_event_t *out, int32_t *arg)
{
    *arg = v;
    switch (ev) {
    case APP_EVENT_STATE_CHANGED:
        *out = HCN_MUSIC_EV_STATE;
        *arg = map_state((PlayerState)v);
        return 1;
    case APP_EVENT_TRACK_CHANGED:     *out = HCN_MUSIC_EV_TRACK;         return 1;
    case APP_EVENT_POSITION_CHANGED:  *out = HCN_MUSIC_EV_POSITION;      return 1;
    case APP_EVENT_PLAYLIST_CHANGED:  *out = HCN_MUSIC_EV_PLAYLIST;      return 1;
    case APP_EVENT_STORAGE_MOUNTED:
    case APP_EVENT_STORAGE_UNMOUNTED:
    case APP_EVENT_SCAN_STARTED:      *out = HCN_MUSIC_EV_DEVICE;        return 1;
    case APP_EVENT_SCAN_PROGRESS:     *out = HCN_MUSIC_EV_SCAN_PROGRESS; return 1;
    case APP_EVENT_SCAN_FINISHED:     *out = HCN_MUSIC_EV_SCAN_DONE;     return 1;
    case APP_EVENT_FAVORITE_CHANGED:  *out = HCN_MUSIC_EV_FAVORITE;      return 1;
    case APP_EVENT_ERROR:
        *out = HCN_MUSIC_EV_ERROR;
        *arg = HCN_MUSIC_EIO;
        return 1;
    default:
        return 0;
    }
}

static void on_app_event(music_app_event_t ev, void *param)
{
    hcn_music_event_t out;
    int32_t arg;
    int v = param ? *(const int *)param : 0;
    if (g_h.cb && map_event(ev, v, &out, &arg))
        g_h.cb(out, arg, g_h.user);
}

static void *dispatch_loop(void *unused)
{
    struct timespec ts;
    (void)unused;
    ts.tv_sec = 0;
    ts.tv_nsec = DISPATCH_PERIOD_NS;
    while (__atomic_load_n(&g_h.run, __ATOMIC_ACQUIRE)) {
        music_adapter_poll();
        nanosleep(&ts, NULL);
    }
    return NULL;
}

static void fill_track(hcn_music_track_t *t, const MusicInfo *m, int32_t device_id)
{
    memset(t, 0, sizeof(*t));
    t->size = sizeof(*t);
    t->uid = m->uid;
    t->device_id = device_id;
    t->duration_ms = m->duration_ms;
    t->track_no = m->track_num;
    t->file_size = m->file_size;
    t->flags = m->id3_parsed ? HCN_MUSIC_TRK_TAGGED : 0u;
    snprintf(t->path, sizeof(t->path), "%s", m->filepath);
    snprintf(t->folder, sizeof(t->folder), "%s", m->folder_path);
    snprintf(t->title, sizeof(t->title), "%s", m->title);
    snprintf(t->artist, sizeof(t->artist), "%s", m->artist);
    snprintf(t->album, sizeof(t->album), "%s", m->album);
}

int hcn_music_abi_check(int header_version)
{
    return header_version == HCN_MUSIC_ABI_VERSION ? HCN_MUSIC_OK : HCN_MUSIC_EINVAL;
}

const char *hcn_music_version(void)
{
    return "hcn_music 0.1.0 phase1";
}

uint32_t hcn_music_backends_built(void)
{
    return 0;
}

hcn_music_t *hcn_music_open(const hcn_music_cfg_t *cfg, int *err)
{
    int rc = HCN_MUSIC_OK;
    hcn_music_t *ret = NULL;

    pthread_mutex_lock(&g_mu);
    if (cfg && cfg->size < sizeof(uint32_t)) {
        rc = HCN_MUSIC_EINVAL;
    } else if (cfg && (cfg->db_path || cfg->audio_dev || cfg->max_tracks)) {
        rc = HCN_MUSIC_ENOTSUP;
    } else if (g_open) {
        rc = HCN_MUSIC_ESTATE;
    } else {
        g_h.cb = cfg ? cfg->cb : NULL;
        g_h.user = cfg ? cfg->cb_user : NULL;
        g_h.th_started = 0;
        music_adapter_clear_event_hooks();
        music_adapter_add_event_hook(on_app_event);
        if (music_adapter_init() != 0) {
            rc = HCN_MUSIC_EIO;
        } else {
            __atomic_store_n(&g_h.run, 1, __ATOMIC_RELEASE);
            if (pthread_create(&g_h.th, NULL, dispatch_loop, NULL) != 0) {
                __atomic_store_n(&g_h.run, 0, __ATOMIC_RELEASE);
                music_adapter_deinit();
                rc = HCN_MUSIC_ENOMEM;
            } else {
                g_h.th_started = 1;
                __atomic_store_n(&g_open, 1, __ATOMIC_RELEASE);
                ret = &g_h;
            }
        }
    }
    pthread_mutex_unlock(&g_mu);
    if (err)
        *err = rc;
    return ret;
}

void hcn_music_close(hcn_music_t *h)
{
    pthread_mutex_lock(&g_mu);
    if (is_handle(h) && !(g_h.th_started && pthread_equal(pthread_self(), g_h.th))) {
        __atomic_store_n(&g_h.run, 0, __ATOMIC_RELEASE);
        pthread_join(g_h.th, NULL);
        g_h.th_started = 0;
        music_adapter_deinit();
        music_adapter_clear_event_hooks();
        __atomic_store_n(&g_open, 0, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&g_mu);
}

int hcn_music_suspend(hcn_music_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_EINVAL;
    music_app_on_acc_off();
    return HCN_MUSIC_OK;
}

int hcn_music_wake(hcn_music_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_EINVAL;
    music_app_on_acc_on();
    return HCN_MUSIC_OK;
}

int hcn_music_device_attach(hcn_music_t *h, const char *mount_point, const char *label,
                            int32_t *device_id)
{
    (void)mount_point; (void)label; (void)device_id;
    return is_handle(h) ? HCN_MUSIC_ENOTSUP : HCN_MUSIC_EINVAL;
}

int hcn_music_device_detach(hcn_music_t *h, int32_t device_id)
{
    (void)device_id;
    return is_handle(h) ? HCN_MUSIC_ENOTSUP : HCN_MUSIC_EINVAL;
}

int hcn_music_device_count(hcn_music_t *h)
{
    return is_handle(h) ? music_app_get_device_count() : HCN_MUSIC_EINVAL;
}

int hcn_music_device_get(hcn_music_t *h, int index, hcn_music_device_t *out)
{
    const storage_device_state_t *d;
    if (!is_handle(h) || !out || out->size != sizeof(*out))
        return HCN_MUSIC_EINVAL;
    d = music_app_get_device(index);
    if (!d || !d->mounted)
        return HCN_MUSIC_ENOENT;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->id = index;
    out->state = d->scanning ? HCN_MUSIC_DEV_SCANNING
               : d->scan_done ? HCN_MUSIC_DEV_READY : HCN_MUSIC_DEV_IDLE;
    out->track_count = d->music_list ? d->music_list->count : 0;
    snprintf(out->mount_point, sizeof(out->mount_point), "%s", d->mount_point);
    snprintf(out->label, sizeof(out->label), "%s", d->volume_uuid);
    return HCN_MUSIC_OK;
}

int hcn_music_scan(hcn_music_t *h, int32_t device_id, uint32_t flags)
{
    (void)flags;
    if (!is_handle(h))
        return HCN_MUSIC_EINVAL;
    if (device_id != HCN_MUSIC_DEVICE_ANY)
        return HCN_MUSIC_ENOTSUP;
    music_app_rescan();
    return HCN_MUSIC_OK;
}

int hcn_music_scan_cancel(hcn_music_t *h, int32_t device_id)
{
    (void)device_id;
    return is_handle(h) ? HCN_MUSIC_ENOTSUP : HCN_MUSIC_EINVAL;
}

int hcn_music_play(hcn_music_t *h, int index)
{
    if (!is_handle(h))
        return HCN_MUSIC_EINVAL;
    return music_app_safe_play(index) == 0 ? HCN_MUSIC_OK : HCN_MUSIC_EBUSY;
}

int hcn_music_pause(hcn_music_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_EINVAL;
    music_app_pause();
    return HCN_MUSIC_OK;
}

int hcn_music_resume(hcn_music_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_EINVAL;
    music_app_resume();
    return HCN_MUSIC_OK;
}

int hcn_music_toggle(hcn_music_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_EINVAL;
    music_app_toggle_play_pause();
    return HCN_MUSIC_OK;
}

int hcn_music_stop(hcn_music_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_EINVAL;
    music_app_stop();
    return HCN_MUSIC_OK;
}

int hcn_music_next(hcn_music_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_EINVAL;
    return music_app_safe_next() == 0 ? HCN_MUSIC_OK : HCN_MUSIC_EBUSY;
}

int hcn_music_prev(hcn_music_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_EINVAL;
    return music_app_safe_prev() == 0 ? HCN_MUSIC_OK : HCN_MUSIC_EBUSY;
}

int hcn_music_seek(hcn_music_t *h, int32_t position_ms)
{
    if (!is_handle(h) || position_ms < 0)
        return HCN_MUSIC_EINVAL;
    music_app_seek(position_ms);
    return HCN_MUSIC_OK;
}

int hcn_music_set_mode(hcn_music_t *h, hcn_music_mode_t mode)
{
    if (!is_handle(h) || (int)mode < HCN_MUSIC_MODE_SEQUENCE || (int)mode > HCN_MUSIC_MODE_SHUFFLE)
        return HCN_MUSIC_EINVAL;
    music_app_set_play_mode((PlayMode)mode);
    return HCN_MUSIC_OK;
}

int hcn_music_get_status(hcn_music_t *h, hcn_music_status_t *out)
{
    const music_app_state_t *st;
    if (!is_handle(h) || !out || out->size != sizeof(*out))
        return HCN_MUSIC_EINVAL;
    st = music_app_get_state();
    if (!st)
        return HCN_MUSIC_ESTATE;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->state = music_app_is_player_locked() ? HCN_MUSIC_ST_PREPARING : map_state(st->player_state);
    out->mode = (int32_t)st->play_mode;
    out->index = music_app_get_current_index();
    out->count = music_app_get_playlist_count();
    out->position_ms = st->current_position_ms;
    out->duration_ms = st->current_duration_ms;
    out->backend = HCN_MUSIC_BACKEND_NONE;
    if (st->current_info) {
        fill_track(&out->track, st->current_info, st->current_device_idx);
        if (music_app_is_favorite())
            out->track.flags |= HCN_MUSIC_TRK_FAVORITE;
    }
    return HCN_MUSIC_OK;
}

int hcn_music_restore_last(hcn_music_t *h, int autoplay)
{
    if (!is_handle(h))
        return HCN_MUSIC_EINVAL;
    if (autoplay)
        return HCN_MUSIC_ENOTSUP;
    music_app_restore_state();
    return HCN_MUSIC_OK;
}

int hcn_music_query_open(hcn_music_t *h, hcn_music_scope_t scope, const char *key,
                         int32_t device_id, uint32_t flags, hcn_music_query_t **out)
{
    (void)scope; (void)key; (void)device_id; (void)flags;
    if (out)
        *out = NULL;
    return is_handle(h) ? HCN_MUSIC_ENOTSUP : HCN_MUSIC_EINVAL;
}

int hcn_music_query_count(const hcn_music_query_t *q)
{
    (void)q;
    return HCN_MUSIC_EINVAL;
}

int hcn_music_query_get(hcn_music_query_t *q, int index, hcn_music_track_t *out)
{
    (void)q; (void)index; (void)out;
    return HCN_MUSIC_EINVAL;
}

int hcn_music_query_range(hcn_music_query_t *q, int first, int n, hcn_music_track_t *out)
{
    (void)q; (void)first; (void)n; (void)out;
    return HCN_MUSIC_EINVAL;
}

void hcn_music_query_close(hcn_music_query_t *q)
{
    (void)q;
}

int hcn_music_group_count(hcn_music_t *h, hcn_music_group_kind_t kind, int32_t device_id)
{
    (void)kind; (void)device_id;
    return is_handle(h) ? HCN_MUSIC_ENOTSUP : HCN_MUSIC_EINVAL;
}

int hcn_music_group_range(hcn_music_t *h, hcn_music_group_kind_t kind, int32_t device_id,
                          int first, int n, hcn_music_group_t *out)
{
    (void)kind; (void)device_id; (void)first; (void)n; (void)out;
    return is_handle(h) ? HCN_MUSIC_ENOTSUP : HCN_MUSIC_EINVAL;
}

int hcn_music_set_queue(hcn_music_t *h, const hcn_music_query_t *q)
{
    (void)q;
    return is_handle(h) ? HCN_MUSIC_ENOTSUP : HCN_MUSIC_EINVAL;
}

int hcn_music_play_query(hcn_music_t *h, const hcn_music_query_t *q, int index)
{
    (void)q; (void)index;
    return is_handle(h) ? HCN_MUSIC_ENOTSUP : HCN_MUSIC_EINVAL;
}

int hcn_music_favorite_set(hcn_music_t *h, const char *path, int on)
{
    (void)path; (void)on;
    return is_handle(h) ? HCN_MUSIC_ENOTSUP : HCN_MUSIC_EINVAL;
}

int hcn_music_favorite_get(hcn_music_t *h, const char *path)
{
    (void)path;
    return is_handle(h) ? HCN_MUSIC_ENOTSUP : HCN_MUSIC_EINVAL;
}

int hcn_music_read_tags(const char *path, hcn_music_track_t *out)
{
    (void)path; (void)out;
    return HCN_MUSIC_ENOTSUP;
}

int hcn_music_get_art(const char *path, uint8_t **data, size_t *size, const char **mime)
{
    (void)path;
    if (data)
        *data = NULL;
    if (size)
        *size = 0;
    if (mime)
        *mime = NULL;
    return HCN_MUSIC_ENOTSUP;
}

void hcn_music_free(void *p)
{
    free(p);
}

hcn_music_lyrics_t *hcn_music_lyrics_open(const char *track_path)
{
    (void)track_path;
    return NULL;
}

int hcn_music_lyrics_count(const hcn_music_lyrics_t *l)
{
    (void)l;
    return HCN_MUSIC_EINVAL;
}

int hcn_music_lyrics_line(const hcn_music_lyrics_t *l, int index, int32_t *time_ms,
                          const char **text)
{
    (void)l; (void)index; (void)time_ms; (void)text;
    return HCN_MUSIC_EINVAL;
}

int hcn_music_lyrics_find(const hcn_music_lyrics_t *l, int32_t time_ms)
{
    (void)l; (void)time_ms;
    return HCN_MUSIC_EINVAL;
}

void hcn_music_lyrics_close(hcn_music_lyrics_t *l)
{
    (void)l;
}
