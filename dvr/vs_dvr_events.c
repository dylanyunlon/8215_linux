#include "vs_dvr.h"
#include "../events/vs_events.h"
#if defined(_WIN32)
#include "mock_mw_api.h"
#else
#include <mw/dvr_mw.h>
#endif
#include <pthread.h>
#include <errno.h>
#include <string.h>
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static vs_dvr_status_t s_status;
static vs_dvr_file_t s_files[VS_DVR_MODE_NUM][VS_DVR_FILELIST_MAX];
static int s_list_mode = -1;
static unsigned s_pending;
static int s_initial_snapshot;
static dvr_file_t s_source_files[DVR_MODE_NUM][DVR_FILELIST_MAX];
/** 观察表仅消费线程访问；独立句柄防止回调内重绑收到本轮旧通知。 */
static struct {
    vs_dvr_subscription_t id;
    vs_dvr_changed_cb_t callback;
    void *context;
} s_observers[8];
static vs_dvr_subscription_t s_next_id;
static unsigned s_users;
static void produced(unsigned changes, void *context)
{
    (void)context;
    dvr_status_t status;
    int mode = -1;
    pthread_mutex_lock(&s_lock);
    if (s_initial_snapshot) {
        changes |= VS_DVR_CHANGED_STATUS | VS_DVR_CHANGED_LIST;
        s_initial_snapshot = 0;
    }
    int copy_list = (changes & VS_DVR_CHANGED_LIST) != 0;
    dvr_copy_snapshot(&status, copy_list ? s_source_files : NULL, copy_list ? &mode : NULL);
    s_status.online = status.online;
    s_status.running = status.running;
    s_status.view_mode = status.view_mode;
    s_status.sd = status.sd;
    s_status.rec = status.rec;
    s_status.lock = status.lock;
    s_status.sd_full = status.sd_full;
    s_status.sd_err = status.sd_err;
    s_status.mic = status.mic;
    s_status.list_ready = status.list_ready;
    s_status.frame_seq = status.frame_seq;
    s_status.decode_ok = status.decode_ok;
    s_status.decode_fail = status.decode_fail;
    s_status.bad_frames = status.bad_frames;
    s_status.loop_min = status.loop_min;
    memcpy(s_status.version, status.version, sizeof(s_status.version));
    s_status.version[sizeof(s_status.version) - 1] = 0;
    for (int bucket = 0; bucket < VS_DVR_MODE_NUM; ++bucket) {
        s_status.file_count[bucket] = status.file_count[bucket];
        if (!copy_list) {
            continue;
        }
        for (int index = 0; index < VS_DVR_FILELIST_MAX; ++index) {
            const dvr_file_t *source = &s_source_files[bucket][index];
            vs_dvr_file_t *target = &s_files[bucket][index];
            memcpy(target->name, source->name, sizeof(target->name));
            target->name[sizeof(target->name) - 1] = 0;
            target->file_no = source->file_no;
            target->year = source->year;
            target->mon = source->mon;
            target->day = source->day;
            target->hour = source->hour;
            target->min = source->min;
            target->sec = source->sec;
            target->locked = source->locked;
        }
    }
    if (copy_list) {
        s_list_mode = mode;
    }
    s_pending |= changes;
    pthread_mutex_unlock(&s_lock);
    vs_events_raise(VS_EVENT_DVR);
}
static void dispatch(void *context)
{
    (void)context;
    pthread_mutex_lock(&s_lock);
    unsigned changes = s_pending;
    s_pending = 0;
    pthread_mutex_unlock(&s_lock);
    vs_dvr_subscription_t handles[8];
    for (unsigned index = 0; index < 8; ++index) {
        handles[index] = s_observers[index].id;
    }
    for (unsigned index = 0; index < 8; ++index) {
        if (handles[index] != 0 && handles[index] == s_observers[index].id) {
            s_observers[index].callback(changes, s_observers[index].context);
        }
    }
}

int vs_dvr_subscribe(vs_dvr_changed_cb_t callback, void *context, vs_dvr_subscription_t *out)
{
    if (callback == NULL || out == NULL) {
        return -EINVAL;
    }
    if (s_next_id == UINT32_MAX) {
        return -ENOSPC;
    }
    for (unsigned index = 0; index < 8; ++index) {
        if (s_observers[index].id != 0) {
            continue;
        }
        if (s_users == 0) {
            vs_events_bind(VS_EVENT_DVR, dispatch, NULL);
            pthread_mutex_lock(&s_lock);
            s_initial_snapshot = 1;
            pthread_mutex_unlock(&s_lock);
            dvr_set_changed_callback(produced, NULL);
        }
        s_observers[index].id = ++s_next_id;
        s_observers[index].callback = callback;
        s_observers[index].context = context;
        ++s_users;
        *out = s_observers[index].id;
        return 0;
    }
    return -ENOSPC;
}

int vs_dvr_unsubscribe(vs_dvr_subscription_t subscription)
{
    if (subscription == 0) {
        return -EINVAL;
    }
    for (unsigned index = 0; index < 8; ++index) {
        if (s_observers[index].id != subscription) {
            continue;
        }
        memset(&s_observers[index], 0, sizeof(s_observers[index]));
        if (--s_users == 0) {
            dvr_set_changed_callback(NULL, NULL);
            vs_events_bind(VS_EVENT_DVR, NULL, NULL);
            pthread_mutex_lock(&s_lock);
            s_pending = 0;
            pthread_mutex_unlock(&s_lock);
        }
        return 0;
    }
    return -ENOENT;
}
void vs_dvr_read_snapshot(vs_dvr_status_t *status,
                          vs_dvr_file_t files[VS_DVR_MODE_NUM][VS_DVR_FILELIST_MAX], int *mode)
{
    pthread_mutex_lock(&s_lock);
    if (status != NULL) {
        *status = s_status;
    }
    if (files != NULL) {
        memcpy(files, s_files, sizeof(s_files));
    }
    if (mode != NULL) {
        *mode = s_list_mode;
    }
    pthread_mutex_unlock(&s_lock);
}
