#ifndef VS_PROJECTION_BACKEND_H
#define VS_PROJECTION_BACKEND_H
#include "vs_projection.h"
/** 仅平台装配使用；函数在消费线程执行，NULL 表示该能力未实现。 */
typedef struct {
    int (*carplay_snapshot)(vs_carplay_snapshot_t *out);
    int (*carplay_request_ui)(void);
    int (*mirror_url)(char *out, size_t capacity);
    int (*mirror_video)(bool enabled);
} vs_projection_backend_t;
/** 注册能力表，CarPlay 快照/命令必须成对；非法 -EINVAL、重复 -EALREADY。 */
int vs_projection_backend_register(const vs_projection_backend_t *value);
/** 消费线程解绑，不销毁平台共享 SDK 实例。 */
void vs_projection_deinit(void);
#endif
