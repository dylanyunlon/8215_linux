#include "radio_model.h"
#include <errno.h>
#include <string.h>

#define RADIO_MODEL_OBSERVERS 8

/** 固定观察槽，静态生命周期；句柄防止派发中退订重绑收到旧一轮通知。 */
typedef struct {
    unsigned id; /**< 0 表示空槽，其他值为本次注册的唯一句柄。 */
    radio_model_changed_cb_t callback; /**< 借用回调，空槽不调用。 */
    void *context; /**< 借用上下文，生命周期覆盖订阅期。 */
} radio_observer_t;

static radio_model_t s_model;
static radio_observer_t s_observers[RADIO_MODEL_OBSERVERS];
static vs_media_subscription_t s_subscription;
static unsigned s_next_id;

int radio_model_read(unsigned changes)
{
    int presets[RADIO_MODEL_PRESETS] = {0};
    int previous_band = s_model.info.band;
    vs_radio_get_info(&s_model.info);
    s_model.range_valid = vs_radio_get_range(s_model.info.band, &s_model.range) == 0;
    int count = vs_radio_get_preset(s_model.info.band, presets, RADIO_MODEL_PRESETS);
    if (count >= 0) {
        s_model.count = count > RADIO_MODEL_PRESETS ? RADIO_MODEL_PRESETS : count;
        memcpy(s_model.presets, presets, sizeof(presets));
    } else if (previous_band != s_model.info.band) {
        s_model.count = 0;
        memset(s_model.presets, 0, sizeof(s_model.presets));
    }
    if (changes != 0) {
        radio_observer_t pending[RADIO_MODEL_OBSERVERS];
        memcpy(pending, s_observers, sizeof(pending));
        for (unsigned index = 0; index < RADIO_MODEL_OBSERVERS; ++index) {
            if (pending[index].id != 0 && s_observers[index].id == pending[index].id)
                pending[index].callback(changes, pending[index].context);
        }
    }
    return count;
}

/** 后端只提交变化提示；消费线程读取，回调内不得重入媒体派发。 */
static void media_changed(unsigned changes, void *context)
{
    (void)context;
    changes &= VS_MEDIA_CHANGED_RADIO | VS_MEDIA_CHANGED_SOURCE;
    if (changes != 0)
        (void)radio_model_read(changes);
}

const radio_model_t *radio_model_get(void)
{
    return &s_model;
}

int radio_model_subscribe(radio_model_changed_cb_t cb, void *ctx, unsigned *out)
{
    if (out == NULL)
        return -EINVAL;
    *out = 0;
    if (cb == NULL)
        return -EINVAL;
    for (unsigned index = 0; index < RADIO_MODEL_OBSERVERS; ++index) {
        if (s_observers[index].id != 0)
            continue;
        if (s_subscription == 0) {
            int result = vs_media_subscribe(media_changed, NULL, &s_subscription);
            if (result != 0)
                return result;
            (void)radio_model_read(0);
        }
        bool collision;
        do {
            ++s_next_id;
            collision = s_next_id == 0;
            for (unsigned item = 0; item < RADIO_MODEL_OBSERVERS; ++item)
                collision = collision || s_observers[item].id == s_next_id;
        } while (collision);
        s_observers[index].id = s_next_id;
        s_observers[index].callback = cb;
        s_observers[index].context = ctx;
        *out = s_next_id;
        return 0;
    }
    return -ENOSPC;
}

int radio_model_unsubscribe(unsigned subscription)
{
    if (subscription == 0)
        return -EINVAL;
    bool found = false;
    bool occupied = false;
    for (unsigned index = 0; index < RADIO_MODEL_OBSERVERS; ++index) {
        if (s_observers[index].id == subscription) {
            memset(&s_observers[index], 0, sizeof(s_observers[index]));
            found = true;
        }
        occupied = occupied || s_observers[index].id != 0;
    }
    if (!found)
        return -ENOENT;
    if (!occupied) {
        (void)vs_media_unsubscribe(s_subscription);
        s_subscription = 0;
    }
    return 0;
}
