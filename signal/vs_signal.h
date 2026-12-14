#ifndef VS_SIGNAL_H
#define VS_SIGNAL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** VS 信号编号；不暴露中间件枚举，已有编号保持稳定。 */
typedef enum {
#define VS_SIGNAL_ENTRY(symbol, number, name, unit) VS_SIGNAL_##symbol = number,
#include "vs_signals.def"
#undef VS_SIGNAL_ENTRY
    VS_SIGNAL_COUNT
} vs_signal_e;

/** 字典元数据，字符串和结构均为静态只读对象，调用方不得释放或修改。 */
typedef struct {
    vs_signal_e id;
    const char *name; /**< 稳定的中性名称，不含中间件枚举字符串。 */
    const char *unit; /**< km/h、rpm、kW、percent、level、bool 或 enum。 */
} vs_signal_descriptor_t;

/** 返回信号字典项，非法 ID 返回 NULL；无需初始化，可用于工具和边界检查。 */
const vs_signal_descriptor_t *vs_signal_descriptor(vs_signal_e id);

/** 信号契约返回值；底层无有效性信息时，成功仅表示读到了当前值。 */
typedef enum {
    VS_SIGNAL_OK = 0,
    VS_SIGNAL_ERR_ARGUMENT = -1,
    VS_SIGNAL_ERR_NOT_READY = -2,
    VS_SIGNAL_ERR_CAPACITY = -3,
    VS_SIGNAL_ERR_NOT_FOUND = -4,
    VS_SIGNAL_ERR_BUSY = -5
} vs_signal_result_e;

/** 独立订阅句柄；0 表示未订阅，不得用信号 ID 代替。 */
typedef uint32_t vs_subscription_t;

/** 回调在 vs_signal_dispatch 调用线程执行；context 由订阅者持有，注销后可释放。
 *  可以在回调内注销或订阅；不得在回调内重新派发、初始化或销毁服务。 */
typedef void (*vs_signal_cb_t)(vs_signal_e id, int32_t value, void *context);

/** 读取当前值；out 必须非空，失败时保持原值。可从工作线程调用。
 *  返回 OK/ARGUMENT/NOT_READY；成功的 0 是正常数据，不表示不可用。
 *  数值沿用已有信号语义；底层未提供采样有效性，不据此承诺硬件在线。 */
int vs_signal_read(vs_signal_e id, int32_t *out);

/** 简便读取，失败返回 0；需要区别失败与有效零值时使用 vs_signal_read。 */
int32_t vs_signal_get(vs_signal_e id);

/** 订阅一个信号，filter=VS_SIGNAL_COUNT 表示全部；最多同时 8 个订阅。
 *  cb/out 必须非空，context 可为空；成功写入独立句柄，失败不修改 out。
 *  订阅不补发初始值，需要先订阅再主动读取。
 *  注册、注销、派发及服务 init/deinit 必须由同一消费线程串行调用。
 *  返回 OK/ARGUMENT/NOT_READY/CAPACITY。 */
int vs_signal_subscribe(vs_signal_e filter, vs_signal_cb_t cb, void *context,
                        vs_subscription_t *out);

/** 注销本句柄，不影响其他订阅者；成功后不再调用其 context。
 *  返回 OK/ARGUMENT/NOT_FOUND。只能在上述消费线程调用。 */
int vs_signal_unsubscribe(vs_subscription_t subscription);

/** 派发最新状态，返回本次回调次数或 NOT_READY/BUSY。
 *  必须在应用循环定期调用；同一信号在两次派发间的更新合并为最新值，
 *  因此只适用于状态信号，不能用来传递按键、计数脉冲等不可丢失事件。
 *  不持有内部数据锁执行回调，本轮回调期间产生的值留到下一轮。 */
int vs_signal_dispatch(void);

#ifdef __cplusplus
}
#endif
#endif
