#ifndef VS_NAVIGATION_BACKEND_H
#define VS_NAVIGATION_BACKEND_H
#include "vs_navigation.h"
/** 平台装配表，注册时复制；后端在消费线程复制数据，不能返回内部借用指针。 */
typedef struct {
    int (*get)(vs_navigation_t *out);
    int (*device_name)(char *out, size_t capacity);
} vs_navigation_backend_t;
/** 注册完整表；非法表 -EINVAL，已注册 -EALREADY，否则 0。 */
int vs_navigation_backend_register(const vs_navigation_backend_t *value);
/** 消费线程解绑平台，不销毁平台共享导航缓存。 */
void vs_navigation_deinit(void);
#endif
