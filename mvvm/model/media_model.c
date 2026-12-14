#include "media_model.h"
#include <errno.h>
#include <string.h>
/** 单例观察表；派发时校验句柄，支持通知期间注销和重新订阅。 */
typedef struct {
    unsigned id;
    media_model_changed_cb_t callback;
    void *context;
} media_observer_t;
static media_model_t model;
static media_observer_t observers[8];
static unsigned next_id, users;
static vs_media_subscription_t service_subscription;
static void read_state(unsigned changes)
{
    if (changes & VS_MEDIA_CHANGED_SOURCE)
        model.source = vs_media_selected();
#ifdef HCN_APP_HAVE_MUSIC
    if (changes & VS_MEDIA_CHANGED_LOCAL)
        vs_music_get_snapshot(&model.music);
#endif
#ifdef HCN_APP_HAVE_BT
    /* 封面完成通知可独立于 ID3 通知，不能沿用旧版本申请新图。 */
    if (changes & (VS_MEDIA_CHANGED_BLUETOOTH | VS_MEDIA_CHANGED_ARTWORK))
        vs_bt_music_get_snapshot(&model.bluetooth);
#endif
}
static void changed(unsigned changes, void *context)
{
    (void)context;
    read_state(changes);
    media_observer_t pending[8];
    memcpy(pending, observers, sizeof(pending));
    for (unsigned index = 0; index < 8; ++index) {
        if (pending[index].id && pending[index].id == observers[index].id)
            pending[index].callback(changes, pending[index].context);
    }
}
int media_model_subscribe(media_model_changed_cb_t cb, void *context, unsigned *out)
{
    if (!cb || !out)
        return -EINVAL;
    *out = 0;
    for (unsigned index = 0; index < 8; ++index) {
        if (observers[index].id)
            continue;
        if (!users) {
            int result = vs_media_subscribe(changed, NULL, &service_subscription);
            if (result)
                return result;
            memset(&model, 0, sizeof(model));
            model.music.index = -1;
            read_state(VS_MEDIA_CHANGED_SOURCE | VS_MEDIA_CHANGED_LOCAL |
                       VS_MEDIA_CHANGED_BLUETOOTH);
        }
        bool occupied;
        do {
            if (++next_id == 0)
                ++next_id;
            occupied = false;
            for (unsigned slot = 0; slot < 8; ++slot)
                occupied |= observers[slot].id == next_id;
        } while (occupied);
        observers[index] = (media_observer_t){next_id, cb, context};
        ++users;
        *out = next_id;
        return 0;
    }
    return -ENOSPC;
}
int media_model_unsubscribe(unsigned subscription)
{
    if (!subscription)
        return -EINVAL;
    for (unsigned index = 0; index < 8; ++index) {
        if (observers[index].id != subscription)
            continue;
        memset(&observers[index], 0, sizeof(observers[index]));
        if (--users == 0) {
            (void)vs_media_unsubscribe(service_subscription);
            service_subscription = 0;
        }
        return 0;
    }
    return -ENOENT;
}
const media_model_t *media_model_get(void)
{
    return &model;
}
