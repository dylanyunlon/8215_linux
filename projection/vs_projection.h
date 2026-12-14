#ifndef VS_PROJECTION_H
#define VS_PROJECTION_H
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/** CarPlay 值快照；connected 与 display_allowed 同时为真才能请求显示。 */
typedef struct {
    bool connected;
    bool display_allowed;
    bool call_active;
} vs_carplay_snapshot_t;
/** 在消费线程复制状态；无后端 -ENODEV，无实例 -EAGAIN，失败保持输出。 */
int vs_carplay_get_snapshot(vs_carplay_snapshot_t *out);
/** 请求 CarPlay 显示；未连接 -ENOTCONN、受限 -EACCES，成功仅表示请求已提交。 */
int vs_carplay_request_ui(void);
/** 复制动态二维码 URL；空 URL -ENODATA，缓冲不足 -ENOSPC，失败不修改输出。 */
int vs_mirror_url_get(char *out, size_t capacity);
/** 启停亿连视频；无 SDK 实现返回 -ENOTSUP，不能将占位函数当作成功。 */
int vs_mirror_video_set(bool enabled);
#ifdef __cplusplus
}
#endif
#endif
