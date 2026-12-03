#include "dev_config.h"

#if MW_MUSIC_ENABLE

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "hcn_music_mw.h"
#include "compat/music_compat.h"
#include "music_adapter.h"
#include "favorite_manager.h"
#include "hal_music.h"
#include "music_app.h"
#include "hal_music_types.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

_Static_assert((int)HCN_MUSIC_MW_MODE_SEQUENCE == (int)PLAY_MODE_SEQUENTIAL, "mode");
_Static_assert((int)HCN_MUSIC_MW_MODE_LOOP_ALL == (int)PLAY_MODE_REPEAT_ALL, "mode");
_Static_assert((int)HCN_MUSIC_MW_MODE_LOOP_ONE == (int)PLAY_MODE_REPEAT_ONE, "mode");
_Static_assert((int)HCN_MUSIC_MW_MODE_SHUFFLE == (int)PLAY_MODE_SHUFFLE, "mode");

_Static_assert((int)HCN_MUSIC_MW_QUEUE_DEVICE == (int)PLAYLIST_TYPE_DEVICE, "queue");
_Static_assert((int)HCN_MUSIC_MW_QUEUE_FOLDER == (int)PLAYLIST_TYPE_FOLDER, "queue");
_Static_assert((int)HCN_MUSIC_MW_QUEUE_FAVORITES == (int)PLAYLIST_TYPE_FAVORITE, "queue");
_Static_assert((int)HCN_MUSIC_MW_QUEUE_ALBUM == (int)PLAYLIST_TYPE_ALBUM, "queue");
_Static_assert((int)HCN_MUSIC_MW_QUEUE_ARTIST == (int)PLAYLIST_TYPE_ARTIST, "queue");
_Static_assert((int)HCN_MUSIC_MW_DEVKIND_USB == (int)STORAGE_TYPE_USB, "kind");
_Static_assert((int)HCN_MUSIC_MW_DEVKIND_SD == (int)STORAGE_TYPE_SD, "kind");
_Static_assert((int)HCN_MUSIC_MW_DEVKIND_FLASH == (int)STORAGE_TYPE_FLASH, "kind");

_Static_assert(HCN_MUSIC_MW_MAX_DEVICES == MAX_STORAGE_DEVICES, "devices");

#define DISPATCH_PERIOD_NS (10 * 1000 * 1000)

struct hcn_music {
    hcn_music_mw_event_cb_t cb;
    void *user;
    pthread_t th;
    int th_started;
    int run;
    int manual;
};

static struct hcn_music g_h;
static int g_open;
static __thread int tl_in_poll;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

static int is_handle(const hcn_music_mw_t *h)
{
    return h == &g_h && __atomic_load_n(&g_open, __ATOMIC_ACQUIRE);
}

static int32_t map_state(PlayerState s)
{
    switch (s) {
    case PLAYER_STATE_IDLE:    return HCN_MUSIC_MW_ST_IDLE;
    case PLAYER_STATE_PLAYING: return HCN_MUSIC_MW_ST_PLAYING;
    case PLAYER_STATE_PAUSED:  return HCN_MUSIC_MW_ST_PAUSED;
    case PLAYER_STATE_STOPPED: return HCN_MUSIC_MW_ST_STOPPED;
    default:                   return HCN_MUSIC_MW_ST_ENDED;
    }
}

static int map_event(music_app_event_t ev, int v, hcn_music_mw_event_t *out, int32_t *arg)
{
    *arg = v;
    switch (ev) {
    case APP_EVENT_STATE_CHANGED:
        *out = HCN_MUSIC_MW_EV_STATE;
        *arg = map_state((PlayerState)v);
        return 1;
    case APP_EVENT_TRACK_CHANGED:     *out = HCN_MUSIC_MW_EV_TRACK;         return 1;
    case APP_EVENT_POSITION_CHANGED:  *out = HCN_MUSIC_MW_EV_POSITION;      return 1;
    case APP_EVENT_PLAYLIST_CHANGED:  *out = HCN_MUSIC_MW_EV_PLAYLIST;      return 1;
    case APP_EVENT_STORAGE_MOUNTED:   *out = HCN_MUSIC_MW_EV_DEVICE_ADDED;   return 1;
    case APP_EVENT_STORAGE_UNMOUNTED: *out = HCN_MUSIC_MW_EV_DEVICE_REMOVED; return 1;
    case APP_EVENT_SCAN_STARTED:      *out = HCN_MUSIC_MW_EV_SCAN_STARTED;   return 1;
    case APP_EVENT_SCAN_PROGRESS:     *out = HCN_MUSIC_MW_EV_SCAN_PROGRESS; return 1;
    case APP_EVENT_SCAN_FINISHED:     *out = HCN_MUSIC_MW_EV_SCAN_DONE;     return 1;
    case APP_EVENT_FAVORITE_CHANGED:  *out = HCN_MUSIC_MW_EV_FAVORITE;      return 1;
    case APP_EVENT_ERROR:
        *out = HCN_MUSIC_MW_EV_ERROR;
        *arg = HCN_MUSIC_MW_EIO;
        return 1;
    default:
        return 0;
    }
}

static void on_app_event(music_app_event_t ev, void *param)
{
    hcn_music_mw_event_t out;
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

static void fill_track(hcn_music_mw_track_t *t, const MusicInfo *m, int32_t device_id)
{
    memset(t, 0, sizeof(*t));
    t->size = sizeof(*t);
    t->uid = m->uid;
    t->device_id = device_id;
    t->duration_ms = m->duration_ms;
    t->track_no = m->track_num;
    t->file_size = m->file_size;
    t->flags = m->id3_parsed ? HCN_MUSIC_MW_TRK_TAGGED : 0u;
    snprintf(t->path, sizeof(t->path), "%s", m->filepath);
    snprintf(t->folder, sizeof(t->folder), "%s", m->folder_path);
    snprintf(t->title, sizeof(t->title), "%s", m->title);
    snprintf(t->artist, sizeof(t->artist), "%s", m->artist);
    snprintf(t->album, sizeof(t->album), "%s", m->album);
}

static const MusicInfo *validated_current(const music_app_state_t *st)
{
    const MusicInfo *ci;
    const storage_device_state_t *dv;
    const MusicList *list;
    const MusicInfo *items;
    int cnt;
    uintptr_t a, lo, hi;

    if (!st)
        return NULL;
    ci = *(const MusicInfo *volatile *)&st->current_info;
    if (!ci)
        return NULL;
    dv = music_app_get_device(st->current_device_idx);
    list = dv ? dv->music_list : NULL;
    if (!list)
        return NULL;
    items = *(const MusicInfo *volatile *)&list->items;
    cnt = *(volatile const int *)&list->count;
    if (!items || cnt <= 0)
        return NULL;
    a = (uintptr_t)ci;
    lo = (uintptr_t)items;
    hi = lo + (uintptr_t)cnt * sizeof(MusicInfo);
    if (a < lo || a >= hi)
        return NULL;
    return ci;
}

int hcn_music_mw_abi_check(int header_version)
{
    return header_version == HCN_MUSIC_MW_ABI_VERSION ? HCN_MUSIC_MW_OK : HCN_MUSIC_MW_EINVAL;
}

const char *hcn_music_mw_version(void)
{
    return "hcn_music_mw 0.1.0";
}

uint32_t hcn_music_mw_backends_built(void)
{
    return 0;
}

hcn_music_mw_t *hcn_music_mw_open(const hcn_music_mw_cfg_t *cfg, int *err)
{
    int rc = HCN_MUSIC_MW_OK;
    hcn_music_mw_t *ret = NULL;

    pthread_mutex_lock(&g_mu);
    if (cfg && cfg->size < sizeof(uint32_t)) {
        rc = HCN_MUSIC_MW_EINVAL;
    } else if (cfg && (cfg->db_path || cfg->audio_dev || cfg->max_tracks)) {
        rc = HCN_MUSIC_MW_ENOTSUP;
    } else if (cfg && (cfg->flags & ~HCN_MUSIC_MW_CFG_MANUAL_POLL)) {
        rc = HCN_MUSIC_MW_EINVAL;
    } else if (g_open) {
        rc = HCN_MUSIC_MW_ESTATE;
    } else if (!hal_music_available()) {
        rc = HCN_MUSIC_MW_ENOTSUP;
    } else {
        g_h.cb = cfg ? cfg->cb : NULL;
        g_h.user = cfg ? cfg->cb_user : NULL;
        g_h.th_started = 0;
        g_h.manual = cfg && (cfg->flags & HCN_MUSIC_MW_CFG_MANUAL_POLL) ? 1 : 0;
        music_adapter_clear_event_hooks();
        music_adapter_add_event_hook(on_app_event);
        if (music_adapter_init() != 0) {
            rc = HCN_MUSIC_MW_EIO;
        } else if (g_h.manual) {
            __atomic_store_n(&g_h.run, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&g_open, 1, __ATOMIC_RELEASE);
            ret = &g_h;
        } else {
            __atomic_store_n(&g_h.run, 1, __ATOMIC_RELEASE);
            if (pthread_create(&g_h.th, NULL, dispatch_loop, NULL) != 0) {
                __atomic_store_n(&g_h.run, 0, __ATOMIC_RELEASE);
                music_adapter_deinit();
                rc = HCN_MUSIC_MW_ENOMEM;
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

void hcn_music_mw_close(hcn_music_mw_t *h)
{
    pthread_mutex_lock(&g_mu);
    if (is_handle(h) && !tl_in_poll && !(g_h.th_started && pthread_equal(pthread_self(), g_h.th))) {
        __atomic_store_n(&g_h.run, 0, __ATOMIC_RELEASE);
        if (g_h.th_started)
            pthread_join(g_h.th, NULL);
        g_h.th_started = 0;
        music_adapter_deinit();
        music_adapter_clear_event_hooks();
        __atomic_store_n(&g_open, 0, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&g_mu);
}

int hcn_music_mw_poll(hcn_music_mw_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    if (!g_h.manual)
        return HCN_MUSIC_MW_ESTATE;
    tl_in_poll++;
    music_adapter_poll();
    tl_in_poll--;
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_suspend(hcn_music_mw_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    music_app_on_acc_off();
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_wake(hcn_music_mw_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    music_app_on_acc_on();
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_device_attach(hcn_music_mw_t *h, const char *mount_point, const char *label,
                            int32_t *device_id)
{
    (void)mount_point; (void)label; (void)device_id;
    return is_handle(h) ? HCN_MUSIC_MW_ENOTSUP : HCN_MUSIC_MW_EINVAL;
}

int hcn_music_mw_device_detach(hcn_music_mw_t *h, int32_t device_id)
{
    (void)device_id;
    return is_handle(h) ? HCN_MUSIC_MW_ENOTSUP : HCN_MUSIC_MW_EINVAL;
}

int hcn_music_mw_device_count(hcn_music_mw_t *h)
{
    return is_handle(h) ? music_app_get_device_count() : HCN_MUSIC_MW_EINVAL;
}

int hcn_music_mw_device_get(hcn_music_mw_t *h, int index, hcn_music_mw_device_t *out)
{
    const storage_device_state_t *d;
    if (!is_handle(h) || !out || out->size != sizeof(*out))
        return HCN_MUSIC_MW_EINVAL;
    d = music_app_get_device(index);
    if (!d || !d->mounted)
        return HCN_MUSIC_MW_ENOENT;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->id = index;
    out->kind = (int32_t)d->type;
    out->state = d->scanning ? HCN_MUSIC_MW_DEV_SCANNING
               : d->scan_done ? HCN_MUSIC_MW_DEV_READY : HCN_MUSIC_MW_DEV_IDLE;
    out->track_count = d->music_list ? d->music_list->count : 0;
    snprintf(out->mount_point, sizeof(out->mount_point), "%s", d->mount_point);
    snprintf(out->label, sizeof(out->label), "%s", d->volume_uuid);
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_scan(hcn_music_mw_t *h, int32_t device_id, uint32_t flags)
{
    (void)flags;
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    if (device_id != HCN_MUSIC_MW_DEVICE_ANY)
        return HCN_MUSIC_MW_ENOTSUP;
    music_app_rescan();
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_scan_cancel(hcn_music_mw_t *h, int32_t device_id)
{
    (void)device_id;
    return is_handle(h) ? HCN_MUSIC_MW_ENOTSUP : HCN_MUSIC_MW_EINVAL;
}

int hcn_music_mw_play(hcn_music_mw_t *h, int index)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    return music_app_safe_play(index) == 0 ? HCN_MUSIC_MW_OK : HCN_MUSIC_MW_EBUSY;
}

int hcn_music_mw_pause(hcn_music_mw_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    music_app_pause();
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_resume(hcn_music_mw_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    music_app_resume();
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_toggle(hcn_music_mw_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    music_app_toggle_play_pause();
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_stop(hcn_music_mw_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    music_app_stop();
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_next(hcn_music_mw_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    return music_app_safe_next() == 0 ? HCN_MUSIC_MW_OK : HCN_MUSIC_MW_EBUSY;
}

int hcn_music_mw_prev(hcn_music_mw_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    return music_app_safe_prev() == 0 ? HCN_MUSIC_MW_OK : HCN_MUSIC_MW_EBUSY;
}

int hcn_music_mw_seek(hcn_music_mw_t *h, int32_t position_ms)
{
    if (!is_handle(h) || position_ms < 0)
        return HCN_MUSIC_MW_EINVAL;
    music_app_seek(position_ms);
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_set_mode(hcn_music_mw_t *h, hcn_music_mw_mode_t mode)
{
    if (!is_handle(h) || (int)mode < HCN_MUSIC_MW_MODE_SEQUENCE || (int)mode > HCN_MUSIC_MW_MODE_SHUFFLE)
        return HCN_MUSIC_MW_EINVAL;
    music_app_set_play_mode((PlayMode)mode);
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_get_status(hcn_music_mw_t *h, hcn_music_mw_status_t *out)
{
    const music_app_state_t *st;
    const MusicInfo *cur;
    if (!is_handle(h) || !out || out->size != sizeof(*out))
        return HCN_MUSIC_MW_EINVAL;
    st = music_app_get_state();
    if (!st)
        return HCN_MUSIC_MW_ESTATE;
    memset(out, 0, sizeof(*out));
    out->size = sizeof(*out);
    out->state = map_state(st->player_state);
    out->busy = music_app_is_player_locked() ? 1 : 0;
    out->mode = (int32_t)st->play_mode;
    out->index = music_app_get_current_index();
    out->count = music_app_get_playlist_count();
    out->position_ms = st->current_position_ms;
    out->duration_ms = st->current_duration_ms;
    out->backend = HCN_MUSIC_MW_BACKEND_NONE;
    out->queue_kind = (int32_t)st->playlist_type;
    out->device_id = st->current_device_idx;
    cur = validated_current(st);
    if (cur) {
        fill_track(&out->track, cur, out->device_id);
        if (favorite_contains(out->track.path))
            out->track.flags |= HCN_MUSIC_MW_TRK_FAVORITE;
    }
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_restore_last(hcn_music_mw_t *h, int autoplay)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    if (autoplay)
        return HCN_MUSIC_MW_ENOTSUP;
    music_app_restore_state();
    return HCN_MUSIC_MW_OK;
}

struct hcn_music_mw_query {
    uint32_t flags;
    hcn_music_mw_scope_t scope;
    int32_t device_id;
    int count;
    int32_t *idx;
    MusicInfo *fav;
    char key[HCN_MUSIC_MW_PATH_MAX];
};

typedef struct {
    int32_t arg;
} fav_evt_t;

static int current_device(void)
{
    const music_app_state_t *st = music_app_get_state();
    return st ? st->current_device_idx : -1;
}

static MusicList *device_list(int32_t device_id, int *dev_out, int *rc)
{
    const storage_device_state_t *dv;
    int cur = current_device();
    int d = device_id == HCN_MUSIC_MW_DEVICE_ANY ? cur : device_id;

    if (d < 0 || d >= music_app_get_device_count()) {
        *rc = HCN_MUSIC_MW_ENOENT;
        return NULL;
    }
    if (d != cur) {
        *rc = HCN_MUSIC_MW_ENOTSUP;
        return NULL;
    }
    dv = music_app_get_device(d);
    if (!dv || !dv->mounted || !dv->music_list) {
        *rc = HCN_MUSIC_MW_ENOENT;
        return NULL;
    }
    if (dev_out)
        *dev_out = d;
    return dv->music_list;
}

static int is_direct_child(const char *path, const char *folder)
{
    size_t n = strlen(folder);
    return strncmp(path, folder, n) == 0 && path[n] == '/' && strchr(path + n + 1, '/') == NULL;
}

static const music_group_t *find_group(hcn_music_mw_scope_t scope, const char *key)
{
    const music_group_t *g = NULL;
    int n = 0, i;

    if (scope == HCN_MUSIC_MW_SCOPE_ALBUM)
        music_app_get_album_list(&g, &n);
    else
        music_app_get_artist_list(&g, &n);
    for (i = 0; g && i < n; i++)
        if (strcmp(g[i].key, key) == 0)
            return &g[i];
    return NULL;
}

static void fill_from_info(hcn_music_mw_track_t *t, const MusicInfo *m, int32_t device_id, uint32_t qflags)
{
    fill_track(t, m, device_id);
    if (!(qflags & HCN_MUSIC_MW_QUERY_LIGHT) && favorite_contains(m->filepath))
        t->flags |= HCN_MUSIC_MW_TRK_FAVORITE;
}

int hcn_music_mw_query_open(hcn_music_mw_t *h, hcn_music_mw_scope_t scope, const char *key,
                         int32_t device_id, uint32_t flags, hcn_music_mw_query_t **out)
{
    hcn_music_mw_query_t *q;
    MusicList *list = NULL;
    int rc = HCN_MUSIC_MW_OK, dev = -1, i, n = 0;

    if (!out)
        return HCN_MUSIC_MW_EINVAL;
    *out = NULL;
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    if (scope == HCN_MUSIC_MW_SCOPE_RECENT)
        return HCN_MUSIC_MW_ENOTSUP;
    if ((scope == HCN_MUSIC_MW_SCOPE_FOLDER || scope == HCN_MUSIC_MW_SCOPE_ALBUM ||
         scope == HCN_MUSIC_MW_SCOPE_ARTIST || scope == HCN_MUSIC_MW_SCOPE_SEARCH) &&
        (!key || !key[0]))
        return HCN_MUSIC_MW_EINVAL;
    if ((int)scope < HCN_MUSIC_MW_SCOPE_ALL || (int)scope > HCN_MUSIC_MW_SCOPE_QUEUE)
        return HCN_MUSIC_MW_EINVAL;

    q = (hcn_music_mw_query_t *)calloc(1, sizeof(*q));
    if (!q)
        return HCN_MUSIC_MW_ENOMEM;
    q->scope = scope;
    q->flags = flags;
    q->device_id = device_id;
    if (key)
        snprintf(q->key, sizeof(q->key), "%s", key);

    if (scope == HCN_MUSIC_MW_SCOPE_FAVORITES) {
        const MusicInfo *f = music_app_get_favorite_list(&n);
        if (n > 0 && f) {
            q->fav = (MusicInfo *)malloc((size_t)n * sizeof(MusicInfo));
            if (!q->fav) {
                free(q);
                return HCN_MUSIC_MW_ENOMEM;
            }
            memcpy(q->fav, f, (size_t)n * sizeof(MusicInfo));
            q->count = n;
        }
        *out = q;
        return HCN_MUSIC_MW_OK;
    }
    if (scope == HCN_MUSIC_MW_SCOPE_QUEUE) {
        *out = q;
        return HCN_MUSIC_MW_OK;
    }

    list = device_list(device_id, &dev, &rc);
    if (!list) {
        free(q);
        return rc;
    }
    q->device_id = dev;

    if (scope == HCN_MUSIC_MW_SCOPE_ALL) {
        q->count = list->count;
    } else {
        q->idx = (int32_t *)malloc((size_t)(list->count > 0 ? list->count : 1) * sizeof(int32_t));
        if (!q->idx) {
            free(q);
            return HCN_MUSIC_MW_ENOMEM;
        }
        if (scope == HCN_MUSIC_MW_SCOPE_FOLDER) {
            for (i = 0; i < list->count; i++)
                if (is_direct_child(list->items[i].filepath, q->key))
                    q->idx[n++] = i;
        } else if (scope == HCN_MUSIC_MW_SCOPE_SEARCH) {
            const MusicInfo **res = (const MusicInfo **)malloc((size_t)(list->count > 0 ? list->count : 1) * sizeof(*res));
            int found;
            if (!res) {
                free(q->idx);
                free(q);
                return HCN_MUSIC_MW_ENOMEM;
            }
            found = music_app_search(q->key, res, list->count);
            for (i = 0; i < found; i++) {
                ptrdiff_t k = res[i] - list->items;
                if (k >= 0 && k < list->count)
                    q->idx[n++] = (int32_t)k;
            }
            free(res);
        } else {
            const music_group_t *g = find_group(scope, q->key);
            if (!g) {
                free(q->idx);
                free(q);
                return HCN_MUSIC_MW_ENOENT;
            }
            for (i = 0; i < g->items.count; i++) {
                ptrdiff_t k = g->items.items[i] ? g->items.items[i] - list->items : -1;
                if (k >= 0 && k < list->count)
                    q->idx[n++] = (int32_t)k;
            }
        }
        q->count = n;
    }
    *out = q;
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_query_count(const hcn_music_mw_query_t *q)
{
    if (!q)
        return HCN_MUSIC_MW_EINVAL;
    if (q->scope == HCN_MUSIC_MW_SCOPE_QUEUE)
        return music_app_get_playlist_count();
    return q->count;
}

static int query_fill(hcn_music_mw_query_t *q, int index, hcn_music_mw_track_t *out)
{
    const MusicInfo *m;
    const MusicInfo *items;
    MusicList *list;
    int rc = HCN_MUSIC_MW_OK, dev = -1, i, cnt;

    if (q->scope == HCN_MUSIC_MW_SCOPE_FAVORITES) {
        if (index < 0 || index >= q->count)
            return HCN_MUSIC_MW_ENOENT;
        fill_from_info(out, &q->fav[index], q->device_id, q->flags);
        return HCN_MUSIC_MW_OK;
    }
    if (q->scope == HCN_MUSIC_MW_SCOPE_QUEUE) {
        if (index < 0 || index >= music_app_get_playlist_count())
            return HCN_MUSIC_MW_ENOENT;
        m = music_app_get_track_info(index);
        if (!m)
            return HCN_MUSIC_MW_ENOENT;
        fill_from_info(out, m, current_device(), q->flags);
        return HCN_MUSIC_MW_OK;
    }
    if (index < 0 || index >= q->count)
        return HCN_MUSIC_MW_ENOENT;
    list = device_list(q->device_id, &dev, &rc);
    if (!list)
        return rc;
    items = *(const MusicInfo *volatile *)&list->items;
    cnt = *(volatile const int *)&list->count;
    i = q->idx ? q->idx[index] : index;
    if (!items || i < 0 || i >= cnt)
        return HCN_MUSIC_MW_ENOENT;
    fill_from_info(out, &items[i], dev, q->flags);
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_query_get(hcn_music_mw_query_t *q, int index, hcn_music_mw_track_t *out)
{
    if (!q || !out)
        return HCN_MUSIC_MW_EINVAL;
    return query_fill(q, index, out);
}

int hcn_music_mw_query_range(hcn_music_mw_query_t *q, int first, int n, hcn_music_mw_track_t *out)
{
    int i, written = 0, total;

    if (!q || !out || first < 0 || n < 0)
        return HCN_MUSIC_MW_EINVAL;
    total = hcn_music_mw_query_count(q);
    for (i = 0; i < n && first + i < total; i++) {
        int rc = query_fill(q, first + i, &out[written]);
        if (rc != HCN_MUSIC_MW_OK)
            return written > 0 ? written : rc;
        written++;
    }
    return written;
}

void hcn_music_mw_query_close(hcn_music_mw_query_t *q)
{
    if (!q)
        return;
    free(q->idx);
    free(q->fav);
    free(q);
}

int hcn_music_mw_group_count(hcn_music_mw_t *h, hcn_music_mw_group_kind_t kind, int32_t device_id)
{
    int n = 0;
    int rc = HCN_MUSIC_MW_OK;

    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    if (!device_list(device_id, NULL, &rc))
        return rc;
    if (kind == HCN_MUSIC_MW_GROUP_FOLDER) {
        const char **f = NULL;
        music_app_get_folder_list(&f, &n);
    } else if (kind == HCN_MUSIC_MW_GROUP_ALBUM) {
        const music_group_t *g = NULL;
        music_app_get_album_list(&g, &n);
    } else if (kind == HCN_MUSIC_MW_GROUP_ARTIST) {
        const music_group_t *g = NULL;
        music_app_get_artist_list(&g, &n);
    } else {
        return HCN_MUSIC_MW_EINVAL;
    }
    return n;
}

int hcn_music_mw_group_range(hcn_music_mw_t *h, hcn_music_mw_group_kind_t kind, int32_t device_id,
                          int first, int n, hcn_music_mw_group_t *out)
{
    MusicList *list;
    int rc = HCN_MUSIC_MW_OK, total = 0, i, written = 0;

    if (!is_handle(h) || !out || first < 0 || n < 0)
        return HCN_MUSIC_MW_EINVAL;
    list = device_list(device_id, NULL, &rc);
    if (!list)
        return rc;
    if (kind == HCN_MUSIC_MW_GROUP_FOLDER) {
        const char **f = NULL;
        music_app_get_folder_list(&f, &total);
        for (i = 0; i < n && first + i < total; i++) {
            int k, cnt = 0;
            const char *name = f[first + i];
            for (k = 0; k < list->count; k++)
                if (is_direct_child(list->items[k].filepath, name))
                    cnt++;
            memset(&out[written], 0, sizeof(out[written]));
            snprintf(out[written].name, sizeof(out[written].name), "%s", name);
            out[written].track_count = cnt;
            written++;
        }
    } else if (kind == HCN_MUSIC_MW_GROUP_ALBUM || kind == HCN_MUSIC_MW_GROUP_ARTIST) {
        const music_group_t *g = NULL;
        if (kind == HCN_MUSIC_MW_GROUP_ALBUM)
            music_app_get_album_list(&g, &total);
        else
            music_app_get_artist_list(&g, &total);
        for (i = 0; i < n && first + i < total; i++) {
            memset(&out[written], 0, sizeof(out[written]));
            snprintf(out[written].name, sizeof(out[written].name), "%s", g[first + i].key);
            out[written].track_count = g[first + i].items.count;
            written++;
        }
    } else {
        return HCN_MUSIC_MW_EINVAL;
    }
    return written;
}

int hcn_music_mw_device_select(hcn_music_mw_t *h, int32_t device_id)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    if (device_id < 0 || device_id >= music_app_get_device_count())
        return HCN_MUSIC_MW_ENOENT;
    music_app_switch_device(device_id);
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_seek_by(hcn_music_mw_t *h, int32_t delta_ms)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    if (delta_ms > 0)
        music_app_seek_forward(delta_ms);
    else if (delta_ms < 0)
        music_app_seek_backward(-delta_ms);
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_queue_restore(hcn_music_mw_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    music_app_restore_full_playlist();
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_set_queue(hcn_music_mw_t *h, const hcn_music_mw_query_t *q)
{
    if (!is_handle(h) || !q)
        return HCN_MUSIC_MW_EINVAL;
    if (q->scope != HCN_MUSIC_MW_SCOPE_ALL)
        return HCN_MUSIC_MW_ENOTSUP;
    music_app_restore_full_playlist();
    return HCN_MUSIC_MW_OK;
}

static int play_index(int index)
{
    return music_app_safe_play(index) == 0 ? HCN_MUSIC_MW_OK : HCN_MUSIC_MW_EBUSY;
}

int hcn_music_mw_play_query(hcn_music_mw_t *h, const hcn_music_mw_query_t *q, int index)
{
    int total, k;
    char path[MUSIC_MAX_PATH_LEN];

    if (!is_handle(h) || !q)
        return HCN_MUSIC_MW_EINVAL;
    if (index < 0)
        return HCN_MUSIC_MW_EINVAL;
    if (q->scope != HCN_MUSIC_MW_SCOPE_FOLDER && index >= hcn_music_mw_query_count(q))
        return HCN_MUSIC_MW_EINVAL;

    switch (q->scope) {
    case HCN_MUSIC_MW_SCOPE_ALL:
        music_app_restore_full_playlist();
        return play_index(index);
    case HCN_MUSIC_MW_SCOPE_QUEUE:
        return play_index(index);
    case HCN_MUSIC_MW_SCOPE_FOLDER:
        if (index != 0)
            return HCN_MUSIC_MW_ENOTSUP;
        music_app_play_folder(q->key);
        return HCN_MUSIC_MW_OK;
    case HCN_MUSIC_MW_SCOPE_ALBUM:
    case HCN_MUSIC_MW_SCOPE_ARTIST: {
        const music_group_t *g = find_group(q->scope, q->key);
        if (!g)
            return HCN_MUSIC_MW_ENOENT;
        music_app_play_group(g, index);
        return HCN_MUSIC_MW_OK;
    }
    case HCN_MUSIC_MW_SCOPE_SEARCH:
        music_app_restore_full_playlist();
        return play_index(q->idx[index]);
    case HCN_MUSIC_MW_SCOPE_FAVORITES:
        snprintf(path, sizeof(path), "%s", q->fav[index].filepath);
        music_app_restore_full_playlist();
        total = music_app_get_playlist_count();
        for (k = 0; k < total; k++) {
            const MusicInfo *m = music_app_get_track_info(k);
            if (m && strcmp(m->filepath, path) == 0)
                return play_index(k);
        }
        return HCN_MUSIC_MW_ENOENT;
    default:
        return HCN_MUSIC_MW_ENOTSUP;
    }
}

static const MusicInfo *find_info_by_path(const char *path)
{
    int d, n = music_app_get_device_count(), i;

    for (d = 0; d < n; d++) {
        const storage_device_state_t *dv = music_app_get_device(d);
        if (!dv || !dv->mounted || !dv->music_list)
            continue;
        for (i = 0; i < dv->music_list->count; i++)
            if (strcmp(dv->music_list->items[i].filepath, path) == 0)
                return &dv->music_list->items[i];
    }
    return NULL;
}

static ret_t fav_evt_idle(const idle_info_t *idle)
{
    fav_evt_t *e = (fav_evt_t *)idle->ctx;
    if (g_h.cb && __atomic_load_n(&g_open, __ATOMIC_ACQUIRE))
        g_h.cb(HCN_MUSIC_MW_EV_FAVORITE, e->arg, g_h.user);
    free(e);
    return RET_REMOVE;
}

static void post_favorite_event(int32_t arg)
{
    fav_evt_t *e = (fav_evt_t *)calloc(1, sizeof(*e));
    if (!e)
        return;
    e->arg = arg;
    idle_queue(fav_evt_idle, e);
}

int hcn_music_mw_favorite_set(hcn_music_mw_t *h, const char *path, int on)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    if (!path || !path[0])
        return HCN_MUSIC_MW_EINVAL;
    if (on) {
        const MusicInfo *m;
        if (favorite_contains(path))
            return HCN_MUSIC_MW_OK;
        m = find_info_by_path(path);
        if (!m)
            return HCN_MUSIC_MW_ENOENT;
        if (!favorite_add(m))
            return HCN_MUSIC_MW_EFULL;
        favorite_save();
        post_favorite_event(1);
    } else {
        if (!favorite_contains(path))
            return HCN_MUSIC_MW_OK;
        favorite_remove(path);
        favorite_save();
        post_favorite_event(0);
    }
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_favorite_get(hcn_music_mw_t *h, const char *path)
{
    if (!is_handle(h) || !path || !path[0])
        return HCN_MUSIC_MW_EINVAL;
    return favorite_contains(path) ? 1 : 0;
}

int hcn_music_mw_toggle_favorite(hcn_music_mw_t *h)
{
    if (!is_handle(h))
        return HCN_MUSIC_MW_EINVAL;
    if (!validated_current(music_app_get_state()))
        return HCN_MUSIC_MW_ENOENT;
    return music_app_toggle_favorite() ? 1 : 0;
}

int hcn_music_mw_read_tags(const char *path, hcn_music_mw_track_t *out)
{
    MusicInfo *mi;
    const char *base;

    if (!path || !path[0] || !out)
        return HCN_MUSIC_MW_EINVAL;
    if (access(path, R_OK) != 0)
        return HCN_MUSIC_MW_ENOENT;
    mi = (MusicInfo *)calloc(1, sizeof(*mi));
    if (!mi)
        return HCN_MUSIC_MW_ENOMEM;
    snprintf(mi->filepath, sizeof(mi->filepath), "%s", path);
    base = strrchr(path, '/');
    snprintf(mi->filename, sizeof(mi->filename), "%s", base ? base + 1 : path);
    if (hal_music_parse_id3v2(path, mi) != 0) {
        free(mi);
        return HCN_MUSIC_MW_EDECODE;
    }
    mi->id3_parsed = 1;
    fill_track(out, mi, -1);
    free(mi);
    return HCN_MUSIC_MW_OK;
}

static const char *sniff_mime(const uint8_t *d, size_t n)
{
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF)
        return "image/jpeg";
    if (n >= 8 && memcmp(d, "\x89PNG\r\n\x1a\n", 8) == 0)
        return "image/png";
    if (n >= 4 && memcmp(d, "GIF8", 4) == 0)
        return "image/gif";
    if (n >= 2 && d[0] == 'B' && d[1] == 'M')
        return "image/bmp";
    return "application/octet-stream";
}

int hcn_music_mw_get_art(const char *path, uint8_t **data, size_t *size, const char **mime)
{
    const music_app_state_t *st;
    const MusicInfo *cur_info;
    uint8_t *buf = NULL;
    int sz = 0;

    if (!path || !path[0] || !data || !size)
        return HCN_MUSIC_MW_EINVAL;
    *data = NULL;
    *size = 0;
    if (mime)
        *mime = NULL;

    st = music_app_get_state();
    cur_info = validated_current(st);
    if (cur_info && strcmp(cur_info->filepath, path) == 0) {
        const uint8_t *cur = NULL;
        int cs = 0;
        if (music_app_get_album_art(&cur, &cs) != 0 || !cur || cs <= 0)
            return HCN_MUSIC_MW_ENOENT;
        buf = (uint8_t *)malloc((size_t)cs);
        if (!buf)
            return HCN_MUSIC_MW_ENOMEM;
        memcpy(buf, cur, (size_t)cs);
        sz = cs;
    } else {
        return hcn_music_mw_extract_art(path, data, size, mime);
    }
    *data = buf;
    *size = (size_t)sz;
    if (mime)
        *mime = sniff_mime(buf, (size_t)sz);
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_extract_art(const char *path, uint8_t **data, size_t *size, const char **mime)
{
    uint8_t *buf = NULL;
    int sz = 0;

    if (!path || !path[0] || !data || !size)
        return HCN_MUSIC_MW_EINVAL;
    *data = NULL;
    *size = 0;
    if (mime)
        *mime = NULL;
    if (music_app_extract_art(path, &buf, &sz) != 0 || !buf || sz <= 0) {
        free(buf);
        return HCN_MUSIC_MW_ENOENT;
    }
    *data = buf;
    *size = (size_t)sz;
    if (mime)
        *mime = sniff_mime(buf, (size_t)sz);
    return HCN_MUSIC_MW_OK;
}

void hcn_music_mw_free(void *p)
{
    free(p);
}

struct hcn_music_mw_lyrics {
    int count;
    lrc_line_t *lines;
};

hcn_music_mw_lyrics_t *hcn_music_mw_lyrics_open(const char *track_path)
{
    const MusicInfo *cur_info = validated_current(music_app_get_state());
    const lrc_data_t *src;
    hcn_music_mw_lyrics_t *l;

    if (!track_path || !cur_info || strcmp(cur_info->filepath, track_path) != 0)
        return NULL;
    src = music_app_get_lyrics();
    if (!src || src->count <= 0 || !src->lines)
        return NULL;
    l = (hcn_music_mw_lyrics_t *)calloc(1, sizeof(*l));
    if (!l)
        return NULL;
    l->lines = (lrc_line_t *)malloc((size_t)src->count * sizeof(lrc_line_t));
    if (!l->lines) {
        free(l);
        return NULL;
    }
    memcpy(l->lines, src->lines, (size_t)src->count * sizeof(lrc_line_t));
    l->count = src->count;
    return l;
}

int hcn_music_mw_lyrics_count(const hcn_music_mw_lyrics_t *l)
{
    return l ? l->count : HCN_MUSIC_MW_EINVAL;
}

int hcn_music_mw_lyrics_line(const hcn_music_mw_lyrics_t *l, int index, int32_t *time_ms,
                          const char **text)
{
    if (!l || index < 0 || index >= l->count)
        return HCN_MUSIC_MW_EINVAL;
    if (time_ms)
        *time_ms = l->lines[index].time_ms;
    if (text)
        *text = l->lines[index].text;
    return HCN_MUSIC_MW_OK;
}

int hcn_music_mw_lyrics_find(const hcn_music_mw_lyrics_t *l, int32_t time_ms)
{
    int lo = 0, hi, result = 0;

    if (!l || l->count <= 0)
        return -1;
    if (time_ms < l->lines[0].time_ms)
        return -1;
    hi = l->count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (l->lines[mid].time_ms <= time_ms) {
            result = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return result;
}

void hcn_music_mw_lyrics_close(hcn_music_mw_lyrics_t *l)
{
    if (!l)
        return;
    free(l->lines);
    free(l);
}

int hcn_music_mw_init(void)
{
    return 0;
}

void hcn_music_mw_deinit(void)
{
    if (__atomic_load_n(&g_open, __ATOMIC_ACQUIRE))
        hcn_music_mw_close(&g_h);
}

#endif
