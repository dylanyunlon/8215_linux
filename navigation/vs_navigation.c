#include "vs_navigation_backend.h"
#include <errno.h>
#include <string.h>
static vs_navigation_backend_t backend;
int vs_navigation_backend_register(const vs_navigation_backend_t *value)
{
    if (!value || !value->get || !value->device_name)
        return -EINVAL;
    if (backend.get)
        return -EALREADY;
    backend = *value;
    return 0;
}
int vs_navigation_get(vs_navigation_t *out)
{
    if (!out)
        return -EINVAL;
    if (!backend.get)
        return -ENODEV;
    vs_navigation_t value = {0};
    int result = backend.get(&value);
    if (!result)
        *out = value;
    return result;
}
int vs_navigation_device_name(char *out, size_t capacity)
{
    if (!out || !capacity)
        return -EINVAL;
    if (!backend.device_name)
        return -ENODEV;
    char value[256] = {0};
    int result = backend.device_name(value, sizeof(value));
    if (result)
        return result;
    size_t size = strlen(value) + 1;
    if (size > capacity)
        return -ENOSPC;
    memcpy(out, value, size);
    return 0;
}
void vs_navigation_deinit(void)
{
    memset(&backend, 0, sizeof(backend));
}
