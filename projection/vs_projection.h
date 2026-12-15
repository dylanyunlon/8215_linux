#ifndef VS_PROJECTION_H
#define VS_PROJECTION_H
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/** 投屏连接流程状态；仅视频流就绪且 visible 为真时才显示真实投屏。 */
typedef enum {
    VS_PROJECTION_IDLE,
    VS_PROJECTION_PREPARING,
    VS_PROJECTION_CONNECTING,
    VS_PROJECTION_CONNECTED,
    VS_PROJECTION_FAILED
} vs_projection_phase_t;
/** 保留既有 CarPlay adapter 的类型与常量，不要求改写已接入的 SDK。 */
typedef vs_projection_phase_t vs_carplay_phase_t;
#define VS_CARPLAY_IDLE VS_PROJECTION_IDLE
#define VS_CARPLAY_PREPARING VS_PROJECTION_PREPARING
#define VS_CARPLAY_CONNECTING VS_PROJECTION_CONNECTING
#define VS_CARPLAY_CONNECTED VS_PROJECTION_CONNECTED
#define VS_CARPLAY_FAILED VS_PROJECTION_FAILED
/** 逻辑屏幕内的目标矩形，单位像素；视频与触摸使用同一矩形。 */
typedef struct {
    int x, y, width, height;
} vs_projection_region_t;
typedef vs_projection_region_t vs_carplay_region_t;
/** SDK 连接值快照；connected 与 display_allowed 同时为真才能请求显示。 */
typedef struct {
    bool connected;
    bool display_allowed;
    bool call_active;
    bool visible;
    bool video_ready;
    vs_projection_phase_t phase;
    int last_error; /**< 最近失败的负 errno；0 表示没有本地错误。 */
} vs_projection_state_t;
typedef vs_projection_state_t vs_carplay_snapshot_t;
/** 投屏方案标识；新增 SDK 通过后端能力表注册，不能将缺失实现视为连接成功。 */
typedef enum {
    VS_PROJECTION_EASYCONN,
    VS_PROJECTION_CARPLAY,
    VS_PROJECTION_ZHIJIAN,
    VS_PROJECTION_PROVIDER_COUNT
} vs_projection_provider_t;
typedef enum {
    VS_PROJECTION_SDK,
    VS_PROJECTION_DEMO
} vs_projection_mode_t;
/** 通用投屏快照，由调用者持有；demo 的 visible 仅表示展示图片，不代表 SDK 连接。 */
typedef struct {
    vs_projection_provider_t provider;
    vs_projection_mode_t mode;
    vs_projection_state_t state;
} vs_projection_snapshot_t;
/** 消费线程配置方案及 SDK/演示模式；无活动会话时调用。
 *  枚举非法 -EINVAL，显示或连接中 -EBUSY；成功发布变更事件。
 *  允许预选尚未注册 SDK 的方案，其后操作返回 -ENOTSUP。 */
int vs_projection_configure(vs_projection_provider_t provider, vs_projection_mode_t mode);
/** 消费线程复制当前方案快照；out 不得为空，失败保持输出，后端错误透传。 */
int vs_projection_get_snapshot(vs_projection_snapshot_t *out);
/** 消费线程提交连接/展示请求；SDK 成功为异步提交，演示只显示图片。 */
int vs_projection_connect(void);
/** 消费线程配置像素区域，矩形必须非空且位于逻辑屏幕正坐标范围。 */
int vs_projection_set_region(const vs_projection_region_t *region);
/** 消费线程更改显示意图；隐藏同时取消连接意图，后端错误透传。 */
int vs_projection_set_visible(bool visible);
/** 消费线程转发逻辑坐标触摸；演示不转发，返回 -ENOTSUP。 */
int vs_projection_touch(bool pressed, int x, int y);
/** 在消费线程复制状态；无后端 -ENODEV，无实例 -EAGAIN，失败保持输出。 */
int vs_carplay_get_snapshot(vs_carplay_snapshot_t *out);
/** 请求 CarPlay 显示；未连接 -ENOTCONN、受限 -EACCES，成功仅表示请求已提交。 */
int vs_carplay_request_ui(void);
/** 以下接口在 UI 消费线程调用；连接异步提交，0 不表示已经连接。
 *  连接目标为当前蓝牙手机；没有后端返回 -ENOTSUP。 */
int vs_carplay_connect(void);
/** 配置显示矩形；width/height 必须为正，x/y 不得为负。 */
int vs_carplay_set_region(const vs_carplay_region_t *region);
/** UI 消费线程设置显示意图；显示需已连接且允许显示，否则返回 -ENOTCONN/-EACCES。
 *  隐藏同时取消未完成的连接意图，不断开已建立会话；后端结果透传，成功异步通知。 */
int vs_carplay_set_visible(bool visible);
/** 转发逻辑屏幕触摸；区域外按下返回 -ERANGE，释放允许在区域外。 */
int vs_carplay_touch(bool pressed, int x, int y);
/** 订阅真实连接/视频状态；回调在消费线程执行，context 为借用指针。 */
typedef void (*vs_projection_changed_cb_t)(void *context);
int vs_projection_subscribe(vs_projection_changed_cb_t callback, void *context, unsigned *out);
int vs_projection_unsubscribe(unsigned subscription);
/** 复制动态二维码 URL；空 URL -ENODATA，缓冲不足 -ENOSPC，失败不修改输出。 */
int vs_mirror_url_get(char *out, size_t capacity);
/** 启停亿连视频；无 SDK 实现返回 -ENOTSUP，不能将占位函数当作成功。 */
int vs_mirror_video_set(bool enabled);
#ifdef __cplusplus
}
#endif
#endif
