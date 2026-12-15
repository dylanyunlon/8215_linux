#ifndef PROJECTION_MODEL_H
#define PROJECTION_MODEL_H
#include <projection/vs_projection.h>
/** 进程共享的投屏状态快照；订阅期间由 VS 事件更新，不持有 UI 对象。 */
typedef struct {
    vs_projection_snapshot_t projection;
} projection_model_t;
/** 状态更新后在 UI 消费线程执行；context 为订阅者借用数据，不得重入事件派发。 */
typedef void (*projection_model_changed_cb_t)(void *context);
/** 在 UI 消费线程订阅共享模型，callback/out 不得为空。
 *  context 可为空，由调用者持有并保持有效至退订；成功向 out 写入非零句柄。
 *  首次订阅同步读取初始快照，不立即调用 callback；后续变化由 VS 事件触发。
 *  返回 0 表示订阅成功；参数非法返回 -EINVAL，容量或句柄耗尽返回 -ENOSPC，
 *  VS 订阅错误透传，失败不修改 out。快照读取失败清除连接与显示状态，保留 IDLE，
 *  并将错误记录于 projection.state.last_error；读取失败本身不代表连接尝试失败。
 */
int projection_model_subscribe(projection_model_changed_cb_t callback, void *context,
                               unsigned *out);
/** 在 UI 消费线程注销 subscription 指定的非零句柄。
 *  返回 0 表示成功；句柄无效或已注销返回 -ENOENT。
 *  最后一个订阅注销时释放 VS 订阅并清空共享快照；函数返回后可释放对应 context。
 */
int projection_model_unsubscribe(unsigned subscription);
/** 在 UI 消费线程获取进程共享快照，始终返回非空只读借用指针，调用者不得释放。
 *  指针在进程存续期有效，内容随事件更新；无订阅或最后退订后内容为零值。
 *  不主动读取 VS；需要最新状态时先由消费线程处理来源事件。
 */
const projection_model_t *projection_model_get(void);
#endif
