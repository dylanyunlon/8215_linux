#ifdef HCN_APP_HAVE_BT
#include "bluetooth_model.h"
#include <errno.h>
#include <string.h>

/** 固定观察槽由 UI 消费线程维护；句柄快照避免回调内重绑收到旧通知。 */
typedef struct {
    unsigned handle;
    bluetooth_model_cb_t callback;
    void *context;
} observer_t;
static observer_t observers[8];
static bluetooth_model_t model;
static unsigned next_handle;
static int service_subscription;

static void changed(unsigned events, void *context)
{
    (void)context;
    model.valid = vs_bt_get_snapshot(&model.snapshot) == 0;
    if (!model.valid)
        memset(&model.snapshot, 0, sizeof(model.snapshot));
    observer_t pending[8];
    memcpy(pending, observers, sizeof(pending));
    for (unsigned index = 0; index < 8; ++index) {
        if (pending[index].handle && observers[index].handle == pending[index].handle)
            pending[index].callback(events, pending[index].context);
    }
}

int bluetooth_model_subscribe(bluetooth_model_cb_t callback, void *context, unsigned *out)
{
    if (!callback || !out)
        return -EINVAL;
    for (unsigned index = 0; index < 8; ++index) {
        if (observers[index].handle)
            continue;
        if (service_subscription == 0) {
            int result = vs_bt_subscribe(changed, NULL);
            if (result < 0)
                return result;
            service_subscription = result;
            model.valid = vs_bt_get_snapshot(&model.snapshot) == 0;
            if (!model.valid)
                memset(&model.snapshot, 0, sizeof(model.snapshot));
        }
        bool occupied;
        do {
            if (++next_handle == 0)
                ++next_handle;
            occupied = false;
            for (unsigned slot = 0; slot < 8; ++slot)
                occupied |= observers[slot].handle == next_handle;
        } while (occupied);
        observers[index] = (observer_t){next_handle, callback, context};
        *out = next_handle;
        return 0;
    }
    return -ENOSPC;
}

void bluetooth_model_unsubscribe(unsigned handle)
{
    if (!handle)
        return;
    for (unsigned index = 0; index < 8; ++index) {
        if (observers[index].handle == handle)
            memset(&observers[index], 0, sizeof(observers[index]));
    }
    for (unsigned index = 0; index < 8; ++index) {
        if (observers[index].handle)
            return;
    }
    if (service_subscription > 0)
        vs_bt_unsubscribe(service_subscription);
    service_subscription = 0;
}

const bluetooth_model_t *bluetooth_model_get(void)
{
    return &model;
}

#endif
