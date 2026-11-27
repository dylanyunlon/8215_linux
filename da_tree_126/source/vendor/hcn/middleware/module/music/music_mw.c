#include "music_mw.h"

#if MW_MUSIC_ENABLE

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "osal.h"
#include "mw_log.h"
#if MW_MSG_MANAGE_ENABLE
#include "msg_manage.h"
#endif

#define MQ_DEPTH 64
#define POSITION_RESTART_MS 2000

typedef enum {
    CMD_HAL = 0,
    CMD_MEDIA,
    CMD_EMIT,
    CMD_QUIT,
} cmd_kind_t;

typedef struct {
    int32_t kind;
    int32_t ev;
    int32_t arg;
    char mount[128];
} cmd_t;

static struct {
    int inited;
    osal_mutex_t lock;
    hal_music_t* hal;
    osal_mq_t* mq;
    osal_sem_t* exit_sem;
    music_track_t* list;
    int count;
    int cap;
    int cur;
    int retried;
    music_mode_t mode;
    int* pool;
    int pool_n;
    unsigned seed;
    music_event_cb_t cb;
    void* cb_user;
    music_scan_ops_t scan;
} g = {0, OSAL_MUTEX_INIT, NULL, NULL, NULL, NULL, 0, 0, -1, 0, MUSIC_MODE_SEQUENTIAL, NULL, 0, 0, NULL, NULL, {NULL, NULL, NULL}};

static void lock(void) { osal_mutex_lock(&g.lock); }
static void unlock(void) { osal_mutex_unlock(&g.lock); }

static void post(const cmd_t* c)
{
    if (!g.mq) return;
    if (osal_mq_send(g.mq, c, 0) != OSAL_OK) mw_log_warn("music_mw: queue full, drop kind=%d\n", (int)c->kind);
}

static void post_emit(music_event_t ev, int32_t arg)
{
    cmd_t c;
    memset(&c, 0, sizeof(c));
    c.kind = CMD_EMIT;
    c.ev = ev;
    c.arg = arg;
    post(&c);
}

static void on_hal_event(hal_music_event_t ev, int32_t arg, void* user)
{
    cmd_t c;
    (void)user;
    memset(&c, 0, sizeof(c));
    c.kind = CMD_HAL;
    c.ev = ev;
    c.arg = arg;
    post(&c);
}

#if MW_MSG_MANAGE_ENABLE
static void on_media(msg_manage_media_event_e event, const msg_manage_media_info_t* info)
{
    cmd_t c;
    if (!info || info->media_type == MW_MSG_MEDIA_UNKNOWN) return;
    memset(&c, 0, sizeof(c));
    c.kind = CMD_MEDIA;
    c.arg = event == MW_MSG_MEDIA_MOUNTED ? 1 : 0;
    strncpy(c.mount, info->mount_point, sizeof(c.mount) - 1);
    post(&c);
}
#endif

static int ensure_cap(int need)
{
    int ncap;
    music_track_t* nl;
    if (need <= g.cap) return 0;
    ncap = g.cap > 0 ? g.cap : MW_MUSIC_LIST_INIT_CAP;
    while (ncap < need) ncap *= 2;
    nl = (music_track_t*)realloc(g.list, (size_t)ncap * sizeof(music_track_t));
    if (!nl) return -1;
    g.list = nl;
    g.cap = ncap;
    return 0;
}

static void pool_reset(void)
{
    free(g.pool);
    g.pool = NULL;
    g.pool_n = 0;
}

static int pool_refill(void)
{
    int i, n = 0;
    free(g.pool);
    g.pool = NULL;
    g.pool_n = 0;
    if (g.count <= 0) return -1;
    g.pool = (int*)malloc((size_t)g.count * sizeof(int));
    if (!g.pool) return -1;
    for (i = 0; i < g.count; i++) {
        if (i != g.cur || g.count == 1) g.pool[n++] = i;
    }
    g.pool_n = n;
    return 0;
}

static int pool_take(void)
{
    int k, v;
    if (g.pool_n <= 0 && pool_refill() != 0) return -1;
    if (g.pool_n <= 0) return -1;
    k = (int)(rand_r(&g.seed) % (unsigned)g.pool_n);
    v = g.pool[k];
    g.pool[k] = g.pool[g.pool_n - 1];
    g.pool_n--;
    return v;
}

static int pick_next(int auto_advance, int* out)
{
    if (g.count <= 0) return -1;
    if (auto_advance && g.mode == MUSIC_MODE_REPEAT_ONE && g.cur >= 0) {
        *out = g.cur;
        return 0;
    }
    if (g.mode == MUSIC_MODE_SHUFFLE) {
        int v = pool_take();
        if (v < 0) return -1;
        *out = v;
        return 0;
    }
    if (g.cur < 0) {
        *out = 0;
        return 0;
    }
    if (g.cur + 1 < g.count) {
        *out = g.cur + 1;
        return 0;
    }
    if (auto_advance && g.mode == MUSIC_MODE_SEQUENTIAL) return 1;
    *out = 0;
    return 0;
}

static int play_index_locked(int index, hal_music_backend_t be)
{
    int rc;
    if (!g.hal) return HAL_MUSIC_ESTATE;
    if (index < 0 || index >= g.count) return HAL_MUSIC_EINVAL;
    g.cur = index;
    g.retried = 0;
    rc = hal_music_play_on(g.hal, be, g.list[index].path, 0);
    if (rc == HAL_MUSIC_OK) post_emit(MUSIC_EV_TRACK, index);
    return rc;
}

static void emit_now(const cmd_t* c)
{
    music_event_cb_t cb;
    void* user;
    music_info_t info;
    lock();
    cb = g.cb;
    user = g.cb_user;
    memset(&info, 0, sizeof(info));
    info.index = g.cur;
    info.duration_ms = g.hal ? hal_music_duration_ms(g.hal) : -1;
    info.backend = g.hal ? (int32_t)hal_music_backend(g.hal) : (int32_t)HAL_MUSIC_BACKEND_NONE;
    info.scan_done = (uint8_t)(c->ev == MUSIC_EV_SCAN && c->arg < 0);
    if (c->kind == CMD_MEDIA) strncpy(info.mount, c->mount, sizeof(info.mount) - 1);
    unlock();
    if (cb) cb((music_event_t)c->ev, c->arg, &info, user);
}

static void handle_finished(void)
{
    int next = -1, r, rc = HAL_MUSIC_OK;
    lock();
    r = pick_next(1, &next);
    if (r == 0) rc = play_index_locked(next, HAL_MUSIC_BACKEND_AUTO);
    unlock();
    if (r == 1) {
        cmd_t c;
        memset(&c, 0, sizeof(c));
        c.kind = CMD_EMIT;
        c.ev = MUSIC_EV_LIST_END;
        emit_now(&c);
    } else if (r == 0 && rc != HAL_MUSIC_OK) {
        cmd_t c;
        memset(&c, 0, sizeof(c));
        c.kind = CMD_EMIT;
        c.ev = MUSIC_EV_ERROR;
        c.arg = rc;
        emit_now(&c);
    }
}

static void handle_error(int32_t code)
{
    int retry = 0, rc = HAL_MUSIC_OK;
    lock();
#if MW_MUSIC_RETRY_SW
    if (g.hal && !g.retried && g.cur >= 0 && g.cur < g.count && hal_music_backend(g.hal) == HAL_MUSIC_BACKEND_HW) {
        g.retried = 1;
        retry = 1;
        rc = hal_music_play_on(g.hal, HAL_MUSIC_BACKEND_SW, g.list[g.cur].path, 0);
    }
#endif
    unlock();
    if (retry && rc == HAL_MUSIC_OK) return;
    {
        cmd_t c;
        memset(&c, 0, sizeof(c));
        c.kind = CMD_EMIT;
        c.ev = MUSIC_EV_ERROR;
        c.arg = retry ? rc : code;
        emit_now(&c);
    }
}

static void handle_hal(const cmd_t* c)
{
    cmd_t e;
    memset(&e, 0, sizeof(e));
    e.kind = CMD_EMIT;
    switch ((hal_music_event_t)c->ev) {
    case HAL_MUSIC_EV_STATE:
        e.ev = MUSIC_EV_STATE;
        e.arg = c->arg;
        emit_now(&e);
        break;
    case HAL_MUSIC_EV_POSITION:
        e.ev = MUSIC_EV_POSITION;
        e.arg = c->arg;
        emit_now(&e);
        break;
    case HAL_MUSIC_EV_FINISHED:
        handle_finished();
        break;
    case HAL_MUSIC_EV_ERROR:
        handle_error(c->arg);
        break;
    default:
        break;
    }
}

static void* ctl_thread(void* arg)
{
    cmd_t c;
    (void)arg;
    for (;;) {
        if (osal_mq_recv(g.mq, &c, OSAL_WAIT_FOREVER) != OSAL_OK) continue;
        if (c.kind == CMD_QUIT) break;
        if (c.kind == CMD_HAL) handle_hal(&c);
        else if (c.kind == CMD_EMIT) emit_now(&c);
        else if (c.kind == CMD_MEDIA) {
            c.ev = MUSIC_EV_MEDIA;
            emit_now(&c);
        }
    }
    osal_sem_post(g.exit_sem);
    return NULL;
}

int music_mw_init(void)
{
    hal_music_cfg_t cfg;
    int err = 0;
    lock();
    if (g.inited) {
        unlock();
        return 0;
    }
    if (!hal_music_abi_check(HAL_MUSIC_ABI_VERSION)) {
        unlock();
        mw_log_error("music_mw: hal_music ABI mismatch\n");
        return HAL_MUSIC_ENOTSUP;
    }
    g.mq = osal_mq_create(sizeof(cmd_t), MQ_DEPTH);
    g.exit_sem = osal_sem_create(0, 1);
    if (!g.mq || !g.exit_sem) {
        if (g.mq) osal_mq_delete(g.mq);
        if (g.exit_sem) osal_sem_delete(g.exit_sem);
        g.mq = NULL;
        g.exit_sem = NULL;
        unlock();
        return HAL_MUSIC_EINVAL;
    }
    memset(&cfg, 0, sizeof(cfg));
    cfg.size = sizeof(cfg);
    cfg.backend = HAL_MUSIC_BACKEND_AUTO;
    cfg.audio_dev = NULL;
    cfg.cb = on_hal_event;
    cfg.cb_user = NULL;
    g.hal = hal_music_open(&cfg, &err);
    if (!g.hal) {
        osal_mq_delete(g.mq);
        osal_sem_delete(g.exit_sem);
        g.mq = NULL;
        g.exit_sem = NULL;
        unlock();
        mw_log_error("music_mw: hal_music_open failed %d\n", err);
        return err < 0 ? err : HAL_MUSIC_EDEVICE;
    }
    g.cur = -1;
    g.seed = (unsigned)time(NULL);
    if (osal_thread_create(NULL, "music_mw", ctl_thread, NULL, 0, 0) != OSAL_OK) {
        hal_music_close(g.hal);
        g.hal = NULL;
        osal_mq_delete(g.mq);
        osal_sem_delete(g.exit_sem);
        g.mq = NULL;
        g.exit_sem = NULL;
        unlock();
        return HAL_MUSIC_EINVAL;
    }
    g.inited = 1;
    unlock();
#if MW_MSG_MANAGE_ENABLE
    msg_manage_set_cb(on_media);
#endif
    return 0;
}

void music_mw_deinit(void)
{
    cmd_t q;
    hal_music_t* h;
    lock();
    if (!g.inited) {
        unlock();
        return;
    }
    g.inited = 0;
    unlock();
#if MW_MSG_MANAGE_ENABLE
    msg_manage_remove_cb(on_media);
#endif
    lock();
    h = g.hal;
    g.hal = NULL;
    unlock();
    hal_music_close(h);
    memset(&q, 0, sizeof(q));
    q.kind = CMD_QUIT;
    osal_mq_send(g.mq, &q, OSAL_WAIT_FOREVER);
    osal_sem_timedwait(g.exit_sem, 2000);
    lock();
    osal_mq_delete(g.mq);
    osal_sem_delete(g.exit_sem);
    g.mq = NULL;
    g.exit_sem = NULL;
    free(g.list);
    g.list = NULL;
    g.count = 0;
    g.cap = 0;
    g.cur = -1;
    pool_reset();
    g.cb = NULL;
    g.cb_user = NULL;
    unlock();
}

void music_mw_set_callback(music_event_cb_t cb, void* user)
{
    lock();
    g.cb = cb;
    g.cb_user = user;
    unlock();
}

int music_mw_set_playlist(const music_track_t* tracks, int count)
{
    int old_cap;
    music_track_t* old_list;
    lock();
    if (count < 0 || (count > 0 && !tracks)) {
        unlock();
        return HAL_MUSIC_EINVAL;
    }
    old_cap = g.cap;
    old_list = g.list;
    if (count > g.cap && ensure_cap(count) != 0) {
        g.cap = old_cap;
        g.list = old_list;
        unlock();
        return HAL_MUSIC_EINVAL;
    }
    if (count > 0) memcpy(g.list, tracks, (size_t)count * sizeof(music_track_t));
    g.count = count;
    g.cur = -1;
    pool_reset();
    unlock();
    return count;
}

int music_mw_playlist_count(void)
{
    int n;
    lock();
    n = g.count;
    unlock();
    return n;
}

int music_mw_get_track(int index, char* out, size_t cap)
{
    lock();
    if (!out || cap == 0 || index < 0 || index >= g.count) {
        unlock();
        return HAL_MUSIC_EINVAL;
    }
    strncpy(out, g.list[index].path, cap - 1);
    out[cap - 1] = '\0';
    unlock();
    return HAL_MUSIC_OK;
}

int music_mw_play(int index)
{
    int rc;
    lock();
    if (index < 0) index = g.cur >= 0 ? g.cur : 0;
    rc = play_index_locked(index, HAL_MUSIC_BACKEND_AUTO);
    unlock();
    return rc;
}

int music_mw_pause(void)
{
    int rc;
    lock();
    rc = g.hal ? hal_music_pause(g.hal) : HAL_MUSIC_ESTATE;
    unlock();
    return rc;
}

int music_mw_resume(void)
{
    int rc;
    lock();
    rc = g.hal ? hal_music_resume(g.hal) : HAL_MUSIC_ESTATE;
    unlock();
    return rc;
}

int music_mw_stop(void)
{
    int rc;
    lock();
    rc = g.hal ? hal_music_stop(g.hal) : HAL_MUSIC_ESTATE;
    unlock();
    return rc;
}

int music_mw_next(void)
{
    int next = -1, r, rc;
    lock();
    r = pick_next(0, &next);
    rc = r == 0 ? play_index_locked(next, HAL_MUSIC_BACKEND_AUTO) : HAL_MUSIC_ESTATE;
    unlock();
    return rc;
}

int music_mw_prev(void)
{
    int target, rc;
    lock();
    if (!g.hal || g.count <= 0) {
        unlock();
        return HAL_MUSIC_ESTATE;
    }
    if (g.cur >= 0 && hal_music_position_ms(g.hal) > POSITION_RESTART_MS) {
        rc = hal_music_play_on(g.hal, HAL_MUSIC_BACKEND_AUTO, g.list[g.cur].path, 0);
        unlock();
        return rc;
    }
    if (g.mode == MUSIC_MODE_SHUFFLE) {
        target = pool_take();
        if (target < 0) target = 0;
    } else if (g.cur <= 0) {
        target = g.count - 1;
    } else {
        target = g.cur - 1;
    }
    rc = play_index_locked(target, HAL_MUSIC_BACKEND_AUTO);
    unlock();
    return rc;
}

int music_mw_seek(int position_ms)
{
    int rc;
    lock();
    rc = g.hal ? hal_music_seek(g.hal, position_ms) : HAL_MUSIC_ESTATE;
    unlock();
    return rc;
}

void music_mw_set_mode(music_mode_t mode)
{
    lock();
    if (mode >= MUSIC_MODE_SEQUENTIAL && mode <= MUSIC_MODE_SHUFFLE) {
        g.mode = mode;
        pool_reset();
    }
    unlock();
}

music_mode_t music_mw_get_mode(void)
{
    music_mode_t m;
    lock();
    m = g.mode;
    unlock();
    return m;
}

hal_music_state_t music_mw_state(void)
{
    hal_music_state_t s;
    lock();
    s = g.hal ? hal_music_state(g.hal) : HAL_MUSIC_ST_IDLE;
    unlock();
    return s;
}

int music_mw_current_index(void)
{
    int i;
    lock();
    i = g.cur;
    unlock();
    return i;
}

int music_mw_position_ms(void)
{
    int p;
    lock();
    p = g.hal ? hal_music_position_ms(g.hal) : 0;
    unlock();
    return p;
}

int music_mw_duration_ms(void)
{
    int d;
    lock();
    d = g.hal ? hal_music_duration_ms(g.hal) : -1;
    unlock();
    return d;
}

hal_music_backend_t music_mw_backend(void)
{
    hal_music_backend_t b;
    lock();
    b = g.hal ? hal_music_backend(g.hal) : HAL_MUSIC_BACKEND_NONE;
    unlock();
    return b;
}

void music_mw_set_scan_ops(const music_scan_ops_t* ops)
{
    lock();
    if (ops) g.scan = *ops;
    else memset(&g.scan, 0, sizeof(g.scan));
    unlock();
}

int music_mw_scan_start(const char* mount_point)
{
    music_scan_ops_t o;
    lock();
    o = g.scan;
    unlock();
    if (!o.start) return HAL_MUSIC_ENOTSUP;
    return o.start(mount_point, o.user);
}

int music_mw_scan_cancel(void)
{
    music_scan_ops_t o;
    lock();
    o = g.scan;
    unlock();
    if (!o.cancel) return HAL_MUSIC_ENOTSUP;
    return o.cancel(o.user);
}

#endif
