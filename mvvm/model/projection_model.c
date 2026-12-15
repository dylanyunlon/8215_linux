#include "projection_model.h"
#include <errno.h>
#include <stdint.h>
#include <string.h>
static projection_model_t model;
static unsigned next_id, service_subscription, users;
/** 订阅期间共享服务快照；观察表仅在消费线程访问。 */
static struct {
    unsigned id;
    projection_model_changed_cb_t callback;
    void *context;
} observers[8];
static void changed(void *unused)
{
    (void)unused;
    vs_projection_snapshot_t value = {0};
    int result = vs_projection_get_snapshot(&value);
    if (result != 0) {
        memset(&value, 0, sizeof(value));
        value.state.phase = VS_PROJECTION_IDLE;
        value.state.last_error = result;
    }
    model.projection = value;
    unsigned handles[8];
    for (unsigned index = 0; index < 8; ++index)
        handles[index] = observers[index].id;
    for (unsigned index = 0; index < 8; ++index) {
        if (handles[index] && handles[index] == observers[index].id)
            observers[index].callback(observers[index].context);
    }
}
int projection_model_subscribe(projection_model_changed_cb_t callback, void *context, unsigned *out)
{
    if (!callback || !out)
        return -EINVAL;
    if (next_id == UINT32_MAX)
        return -ENOSPC;
    for (unsigned index = 0; index < 8; ++index) {
        if (observers[index].id)
            continue;
        if (!users) {
            int result = vs_projection_subscribe(changed, NULL, &service_subscription);
            if (result)
                return result;
            memset(&model, 0, sizeof(model));
            changed(NULL);
        }
        observers[index].id = ++next_id;
        observers[index].callback = callback;
        observers[index].context = context;
        ++users;
        *out = observers[index].id;
        return 0;
    }
    return -ENOSPC;
}
int projection_model_unsubscribe(unsigned subscription)
{
    for (unsigned index = 0; index < 8; ++index) {
        if (subscription && observers[index].id == subscription) {
            memset(&observers[index], 0, sizeof(observers[index]));
            if (--users == 0) {
                (void)vs_projection_unsubscribe(service_subscription);
                service_subscription = 0;
                memset(&model, 0, sizeof(model));
            }
            return 0;
        }
    }
    return -ENOENT;
}
const projection_model_t *projection_model_get(void)
{
    return &model;
}
