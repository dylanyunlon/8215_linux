#include "vs_projection_backend.h"
#include <errno.h>
#include <string.h>
static vs_projection_backend_t backend;
static bool registered;
int vs_projection_backend_register(const vs_projection_backend_t *value)
{
    if (!value || (!!value->carplay_snapshot != !!value->carplay_request_ui))
        return -EINVAL;
    if (registered)
        return -EALREADY;
    backend = *value;
    registered = true;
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
}
