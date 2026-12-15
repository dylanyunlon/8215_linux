#include "vs_projection_backend.h"
#include <errno.h>
#include <string.h>
#include "../events/vs_events.h"
#include <stdint.h>
static vs_projection_backend_t backend;
static bool registered;
static vs_projection_provider_t selected_provider = VS_PROJECTION_EASYCONN;
static vs_projection_mode_t selected_mode = VS_PROJECTION_SDK;
static bool demo_visible;
static vs_projection_provider_backend_t providers[VS_PROJECTION_PROVIDER_COUNT];
int vs_projection_backend_register(const vs_projection_backend_t *value)
{
    if (!value || (!!value->carplay_snapshot != !!value->carplay_request_ui))
        return -EINVAL;
    if (registered)
        return -EALREADY;
    backend = *value;
    registered = true;
    vs_projection_backend_notify();
    return 0;
}
int vs_carplay_get_snapshot(vs_carplay_snapshot_t *out)
{
    if (!out)
        return -EINVAL;
    if (!backend.carplay_snapshot)
        return -ENODEV;
    vs_carplay_snapshot_t value = {0};
    int result = backend.carplay_snapshot(&value);
    if (!result)
        *out = value;
    return result;
}
int vs_carplay_request_ui(void)
{
    vs_carplay_snapshot_t state;
    int result = vs_carplay_get_snapshot(&state);
    if (result)
        return result;
    if (!state.connected)
        return -ENOTCONN;
    if (!state.display_allowed)
        return -EACCES;
    return backend.carplay_request_ui();
}
int vs_mirror_url_get(char *out, size_t capacity)
{
    if (!out || !capacity)
        return -EINVAL;
    if (!backend.mirror_url)
        return -ENODEV;
    char value[1024] = {0};
    int result = backend.mirror_url(value, sizeof(value));
    if (result)
        return result;
    if (!value[0])
        return -ENODATA;
    size_t size = strlen(value) + 1;
    if (size > capacity)
        return -ENOSPC;
    memcpy(out, value, size);
    return 0;
}
int vs_mirror_video_set(bool enabled)
{
    return backend.mirror_video ? backend.mirror_video(enabled) : -ENOTSUP;
}
void vs_projection_deinit(void)
{
    memset(&backend, 0, sizeof(backend));
    registered = false;
    memset(providers, 0, sizeof(providers));
    selected_provider = VS_PROJECTION_EASYCONN;
    selected_mode = VS_PROJECTION_SDK;
    demo_visible = false;
    vs_projection_backend_notify();
}

/** 观察表由消费线程拥有；异步后端只通过事件队列提交派发。 */
static struct {
    unsigned id;
    vs_projection_changed_cb_t callback;
    void *context;
} observers[8];
static unsigned next_id;
static void projection_dispatch(void *unused)
{
    (void)unused;
    unsigned handles[8];
    for (unsigned index = 0; index < 8; ++index)
        handles[index] = observers[index].id;
    for (unsigned index = 0; index < 8; ++index) {
        if (handles[index] && handles[index] == observers[index].id)
            observers[index].callback(observers[index].context);
    }
}
void vs_projection_backend_notify(void)
{
    (void)vs_events_post(projection_dispatch, NULL);
}
int vs_projection_subscribe(vs_projection_changed_cb_t callback, void *context, unsigned *out)
{
    if (!callback || !out)
        return -EINVAL;
    if (next_id == UINT32_MAX)
        return -ENOSPC;
    for (unsigned index = 0; index < 8; ++index) {
        if (observers[index].id)
            continue;
        observers[index].id = ++next_id;
        observers[index].callback = callback;
        observers[index].context = context;
        *out = observers[index].id;
        return 0;
    }
    return -ENOSPC;
}
int vs_projection_unsubscribe(unsigned subscription)
{
    for (unsigned index = 0; index < 8; ++index) {
        if (subscription && observers[index].id == subscription) {
            memset(&observers[index], 0, sizeof(observers[index]));
            return 0;
        }
    }
    return -ENOENT;
}
int vs_carplay_connect(void)
{
    int result = backend.carplay_connect ? backend.carplay_connect() : -ENOTSUP;
    if (result == 0)
        vs_projection_backend_notify();
    return result;
}
int vs_carplay_set_region(const vs_carplay_region_t *region)
{
    if (!region || region->x < 0 || region->y < 0 || region->width <= 0 || region->height <= 0)
        return -EINVAL;
    return backend.carplay_set_region ? backend.carplay_set_region(region) : -ENOTSUP;
}
int vs_carplay_set_visible(bool visible)
{
    if (visible) {
        vs_carplay_snapshot_t state;
        int result = vs_carplay_get_snapshot(&state);
        if (result != 0)
            return result;
        if (!state.connected)
            return -ENOTCONN;
        if (!state.display_allowed)
            return -EACCES;
    }
    int result = backend.carplay_set_visible ? backend.carplay_set_visible(visible) : -ENOTSUP;
    if (result == 0)
        vs_projection_backend_notify();
    return result;
}
int vs_carplay_touch(bool pressed, int x, int y)
{
    return backend.carplay_touch ? backend.carplay_touch(pressed, x, y) : -ENOTSUP;
}

int vs_projection_provider_backend_register(vs_projection_provider_t provider,
                                          const vs_projection_provider_backend_t *value)
{
    if ((unsigned)provider >= VS_PROJECTION_PROVIDER_COUNT || !value || !value->snapshot ||
        !value->connect || !value->set_region || !value->set_visible)
        return -EINVAL;
    if (providers[provider].snapshot)
        return -EALREADY;
    providers[provider] = *value;
    vs_projection_backend_notify();
    return 0;
}

/** 未迁移的 CarPlay adapter 复用原能力表；其它方案只使用各自注册的 SDK。 */
static vs_projection_provider_backend_t selected_backend(void)
{
    vs_projection_provider_backend_t value = providers[selected_provider];
    if (!value.snapshot && selected_provider == VS_PROJECTION_CARPLAY) {
        value.snapshot = backend.carplay_snapshot;
        value.connect = backend.carplay_connect;
        value.set_region = backend.carplay_set_region;
        value.set_visible = backend.carplay_set_visible;
        value.touch = backend.carplay_touch;
    }
    return value;
}

int vs_projection_configure(vs_projection_provider_t provider, vs_projection_mode_t mode)
{
    if ((unsigned)provider >= VS_PROJECTION_PROVIDER_COUNT ||
        (mode != VS_PROJECTION_SDK && mode != VS_PROJECTION_DEMO))
        return -EINVAL;
    if (provider == selected_provider && mode == selected_mode)
        return 0;
    vs_projection_snapshot_t state;
    int result = vs_projection_get_snapshot(&state);
    if (result != 0 && result != -ENOTSUP && result != -ENODEV && result != -EAGAIN)
        return result;
    if (result == 0 && (state.state.visible || state.state.connected ||
        state.state.phase == VS_PROJECTION_PREPARING || state.state.phase == VS_PROJECTION_CONNECTING))
        return -EBUSY;
    selected_provider = provider;
    selected_mode = mode;
    demo_visible = false;
    vs_projection_backend_notify();
    return 0;
}

int vs_projection_get_snapshot(vs_projection_snapshot_t *out)
{
    if (!out)
        return -EINVAL;
    vs_projection_snapshot_t value = {0};
    value.provider = selected_provider;
    value.mode = selected_mode;
    if (selected_mode == VS_PROJECTION_DEMO) {
        value.state.visible = demo_visible;
    } else {
        vs_projection_provider_backend_t sdk = selected_backend();
        int result = sdk.snapshot ? sdk.snapshot(&value.state) : -ENOTSUP;
        if (result != 0)
            return result;
    }
    *out = value;
    return 0;
}

int vs_projection_connect(void)
{
    int result;
    if (selected_mode == VS_PROJECTION_DEMO) {
        demo_visible = true;
        result = 0;
    } else {
        vs_projection_provider_backend_t sdk = selected_backend();
        result = sdk.connect ? sdk.connect() : -ENOTSUP;
    }
    if (result == 0)
        vs_projection_backend_notify();
    return result;
}

int vs_projection_set_region(const vs_projection_region_t *region)
{
    if (!region || region->x < 0 || region->y < 0 || region->width <= 0 || region->height <= 0)
        return -EINVAL;
    if (selected_mode == VS_PROJECTION_DEMO)
        return 0;
    vs_projection_provider_backend_t sdk = selected_backend();
    return sdk.set_region ? sdk.set_region(region) : -ENOTSUP;
}

int vs_projection_set_visible(bool visible)
{
    int result;
    if (selected_mode == VS_PROJECTION_DEMO) {
        demo_visible = visible;
        result = 0;
    } else {
        vs_projection_provider_backend_t sdk = selected_backend();
        if (visible) {
            vs_projection_snapshot_t state;
            result = vs_projection_get_snapshot(&state);
            if (result != 0)
                return result;
            if (!state.state.connected)
                return -ENOTCONN;
            if (!state.state.display_allowed)
                return -EACCES;
        }
        result = sdk.set_visible ? sdk.set_visible(visible) : -ENOTSUP;
    }
    if (result == 0)
        vs_projection_backend_notify();
    return result;
}

int vs_projection_touch(bool pressed, int x, int y)
{
    if (selected_mode == VS_PROJECTION_DEMO)
        return -ENOTSUP;
    vs_projection_provider_backend_t sdk = selected_backend();
    return sdk.touch ? sdk.touch(pressed, x, y) : -ENOTSUP;
}
