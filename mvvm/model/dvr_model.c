#include "dvr_model.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
static dvr_model_t s_model;
/** 消费线程拥有观察表，服务快照和帧缓冲由所有订阅者共享。 */
static struct {
    unsigned id;
    dvr_model_changed_cb_t callback;
    void *context;
} s_observers[8];
static unsigned s_users;
static unsigned s_next_id;
static vs_dvr_subscription_t s_service_subscription;

static void service_changed(unsigned changes, void *context)
{
    (void)context;
    dvr_model_update(changes);
    unsigned handles[8];
    for (unsigned index = 0; index < 8; ++index) {
        handles[index] = s_observers[index].id;
    }
    for (unsigned index = 0; index < 8; ++index) {
        if (handles[index] != 0 && handles[index] == s_observers[index].id) {
            s_observers[index].callback(changes, s_observers[index].context);
        }
    }
}

int dvr_model_subscribe(dvr_model_changed_cb_t callback, void *context, unsigned *out)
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
            int result = vs_dvr_subscribe(service_changed, NULL, &s_service_subscription);
            if (result != 0) {
                return result;
            }
            dvr_model_update(VS_DVR_CHANGED_STATUS | VS_DVR_CHANGED_LIST);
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

int dvr_model_unsubscribe(unsigned subscription)
{
    if (subscription == 0) {
        return -EINVAL;
    }
    for (unsigned index = 0; index < 8; ++index) {
        if (s_observers[index].id == subscription) {
            memset(&s_observers[index], 0, sizeof(s_observers[index]));
            if (--s_users == 0) {
                (void)vs_dvr_unsubscribe(s_service_subscription);
                s_service_subscription = 0;
                dvr_model_close();
            }
            return 0;
        }
    }
    return -ENOENT;
}
const dvr_model_t *dvr_model_get(void)
{
    return &s_model;
}
void dvr_model_update(unsigned changes)
{
    if (!(changes & (VS_DVR_CHANGED_STATUS | VS_DVR_CHANGED_LIST | VS_DVR_CHANGED_FRAME))) {
        return;
    }
    bool copy_list = (changes & VS_DVR_CHANGED_LIST) != 0;
    vs_dvr_read_snapshot(&s_model.status, copy_list ? s_model.files : NULL,
                         copy_list ? &s_model.list_mode : NULL);
    if (!s_model.status.online || !s_model.status.running) {
        s_model.software_frame = false;
        return;
    }
    if ((changes & VS_DVR_CHANGED_FRAME) && s_model.rgba != NULL) {
        s_model.software_frame = vs_dvr_get_preview_rgba(s_model.rgba, s_model.width * 4,
                                                         s_model.width, s_model.height) == 0;
        s_model.frame_seq = s_model.status.frame_seq;
    }
}
bool dvr_model_resize(int width, int height)
{
    if (width <= 0 || height <= 0 || (size_t)width > SIZE_MAX / 4 / (size_t)height) {
        return false;
    }
    if (s_model.width == width && s_model.height == height && s_model.rgba != NULL) {
        return true;
    }
    uint8_t *rgba = malloc((size_t)width * height * 4);
    if (rgba == NULL) {
        return false;
    }
    free(s_model.rgba);
    s_model.rgba = rgba;
    s_model.width = width;
    s_model.height = height;
    s_model.software_frame = false;
    s_model.frame_seq = 0;
    return true;
}
void dvr_model_close(void)
{
    if (s_users != 0) {
        return;
    }
    free(s_model.rgba);
    memset(&s_model, 0, sizeof(s_model));
    s_model.list_mode = -1;
}
int dvr_model_file(int mode, uint16_t index, vs_dvr_file_t *out)
{
    if (out == NULL || mode < 0 || mode >= VS_DVR_MODE_NUM ||
        index >= s_model.status.file_count[mode] || index >= VS_DVR_FILELIST_MAX) {
        return -1;
    }
    *out = s_model.files[mode][index];
    return 0;
}
