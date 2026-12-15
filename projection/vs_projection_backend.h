#ifndef VS_PROJECTION_BACKEND_H
#define VS_PROJECTION_BACKEND_H
#include "vs_projection.h"
#ifdef __cplusplus
extern "C" {
#endif
/** 仅平台装配使用；函数在消费线程执行，NULL 表示该能力未实现。 */
typedef struct {
    int (*carplay_snapshot)(vs_carplay_snapshot_t *out);
    int (*carplay_request_ui)(void);
    int (*mirror_url)(char *out, size_t capacity);
    int (*mirror_video)(bool enabled);
    int (*carplay_connect)(void);
    int (*carplay_set_region)(const vs_carplay_region_t *region);
    int (*carplay_set_visible)(bool visible);
    int (*carplay_touch)(bool pressed, int x, int y);
} vs_projection_backend_t;
/** 单个投屏 SDK 的通用能力表；平台持有 SDK，VS 仅复制函数指针。
 *  所有调用在消费线程执行；异步回调仅调用 vs_projection_backend_notify()。 */
typedef struct {
    int (*snapshot)(vs_projection_state_t *out);
    int (*connect)(void);
    int (*set_region)(const vs_projection_region_t *region);
    int (*set_visible)(bool visible);
    int (*touch)(bool pressed, int x, int y);
} vs_projection_provider_backend_t;
/** 消费线程为方案注册 SDK，必需 snapshot/connect/set_region/set_visible。
 *  touch 可为空；非法 -EINVAL，重复 -EALREADY，能力表按值复制。 */
int vs_projection_provider_backend_register(vs_projection_provider_t provider,
                                          const vs_projection_provider_backend_t *value);
/** 注册能力表，CarPlay 快照/命令必须成对；非法 -EINVAL、重复 -EALREADY。 */
int vs_projection_backend_register(const vs_projection_backend_t *value);
/** 消费线程解绑，不销毁平台共享 SDK 实例。 */
void vs_projection_deinit(void);
/** 任意后端线程提交状态变化；不直接调用 UI 订阅者。 */
void vs_projection_backend_notify(void);
#ifdef __cplusplus
}
#endif
#endif
