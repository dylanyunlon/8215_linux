#include "call_viewmodel.h"
#include <errno.h>
#include <string.h>
#ifdef HCN_APP_HAVE_BT
#include "../model/bluetooth_model.h"
#include <stdio.h>
#endif

static call_viewmodel_t state;
#ifdef HCN_APP_HAVE_BT
static unsigned subscription;
static call_viewmodel_changed_cb_t notify;
static void *notify_context;

/** 无效或已结束的通话清空个人信息；仅显示状态变化才通知 View。 */
static bool update(void)
{
    const bluetooth_model_t *model = bluetooth_model_get();
    call_viewmodel_t next = {0};
    next.active = model->valid &&
                  (model->snapshot.in_call || model->snapshot.call_state != VS_BT_CALL_STATE_IDLE);
    if (next.active) {
        next.incoming = model->snapshot.call_state == VS_BT_CALL_STATE_INCOMING;
        snprintf(next.number, sizeof(next.number), "%s", model->snapshot.active_number);
        snprintf(next.contact, sizeof(next.contact), "%s", model->snapshot.active_contact_name);
    }
    bool changed = state.active != next.active || state.incoming != next.incoming ||
                   strcmp(state.number, next.number) != 0 || strcmp(state.contact, next.contact) != 0;
    state = next;
    return changed;
}

static void model_changed(unsigned changes, void *context)
{
    (void)context;
    if ((changes & VS_BT_EVENT_STATE) && update() && notify)
        notify(notify_context);
}
#endif

int call_viewmodel_open(call_viewmodel_changed_cb_t callback, void *context)
{
    if (callback == NULL)
        return -EINVAL;
#ifdef HCN_APP_HAVE_BT
    if (subscription)
        return -EBUSY;
    int result = bluetooth_model_subscribe(model_changed, NULL, &subscription);
    if (result != 0)
        return result;
    notify = callback;
    notify_context = context;
    (void)update();
    return 0;
#else
    (void)context;
    return -ENODEV;
#endif
}

void call_viewmodel_close(void)
{
#ifdef HCN_APP_HAVE_BT
    notify = NULL;
    notify_context = NULL;
    bluetooth_model_unsubscribe(subscription);
    subscription = 0;
#endif
    memset(&state, 0, sizeof(state));
}

const call_viewmodel_t *call_viewmodel_get(void)
{
    return &state;
}

int call_viewmodel_accept(void)
{
#ifdef HCN_APP_HAVE_BT
    return vs_bt_accept_call();
#else
    return -ENODEV;
#endif
}

int call_viewmodel_hangup(void)
{
#ifdef HCN_APP_HAVE_BT
    return vs_bt_hangup_call();
#else
    return -ENODEV;
#endif
}
