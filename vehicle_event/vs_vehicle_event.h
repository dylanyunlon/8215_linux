#ifndef VS_VEHICLE_EVENT_H
#define VS_VEHICLE_EVENT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VS_VEHICLE_EVENT_EXECUTION_RESULT = 0,
    VS_VEHICLE_EVENT_CHARGER_FAULT,
    VS_VEHICLE_EVENT_OVERFLOW, /**< VS 队列丢失通知，不是 MCU 协议事件。 */
    VS_VEHICLE_EVENT_COUNT     /**< 订阅全部类型。 */
} vs_vehicle_event_type_e;

typedef enum {
    VS_VEHICLE_RESULT_SUCCESS = 0,
    VS_VEHICLE_RESULT_FAILURE,
    VS_VEHICLE_RESULT_UNSUPPORTED,
    VS_VEHICLE_RESULT_INVALID_PARAM,
    VS_VEHICLE_RESULT_BUSY,
    VS_VEHICLE_RESULT_STATE_NOT_ALLOWED,
    VS_VEHICLE_RESULT_PERMISSION_DENIED
} vs_vehicle_execution_result_e;

typedef enum {
    VS_VEHICLE_FAULT_RAISED = 0,
    VS_VEHICLE_FAULT_RECOVERED
} vs_vehicle_fault_transition_e;

typedef enum {
    VS_VEHICLE_SEVERITY_INFO = 0,
    VS_VEHICLE_SEVERITY_WARNING,
    VS_VEHICLE_SEVERITY_CRITICAL,
    VS_VEHICLE_SEVERITY_UNKNOWN = 255
} vs_vehicle_severity_e;

typedef struct {
    vs_vehicle_event_type_e type;
    uint64_t sequence; /**< VS 本次运行接收序号；溢出通知为 0，不是 MCU Seq。 */
    union {
        struct {
            uint16_t original_msg_id;
            uint16_t original_seq; /**< 原请求 Seq，不是应答帧 Seq。 */
            vs_vehicle_execution_result_e result;
        } execution_result;
        struct {
            uint8_t fault_code; /**< 保留 MCU 充电器故障码原值。 */
            vs_vehicle_fault_transition_e transition;
            vs_vehicle_severity_e severity;
        } charger_fault;
        struct {
            uint64_t dropped_total; /**< 本次运行累计丢弃量，通知可合并。 */
        } overflow;
    } data;
} vs_vehicle_event_t;

typedef uint32_t vs_vehicle_event_subscription_t;
typedef void (*vs_vehicle_event_cb_t)(const vs_vehicle_event_t *event, void *context);

typedef struct {
    uint64_t received; /**< 已接收的底层事件数，包含队列满丢弃。 */
    uint64_t dropped;
    uint32_t queued;
    uint32_t high_watermark;
} vs_vehicle_event_stats_t;

/** vs_init 后使用；返回 0 或负 errno，失败不改 out。
 * 最多 8 个订阅，filter=COUNT 为全部；任何订阅都会收到 OVERFLOW。
 * 不补发订阅前的事件，无当前故障快照。context 借用，注销后可释放。
 * 订阅/注销/派发/init/deinit 由同一 UI 消费线程串行调用。
 * 回调可订阅/注销，不得重入派发、init/deinit；event 仅回调期间有效。
 * FIFO 容量 64，满时丢新事件；不提供去重、补报或绝不丢失保证。 */
int vs_vehicle_event_subscribe(vs_vehicle_event_type_e filter, vs_vehicle_event_cb_t callback,
                               void *context, vs_vehicle_event_subscription_t *out);
int vs_vehicle_event_unsubscribe(vs_vehicle_event_subscription_t subscription);
/** 任意线程读取；每次服务重新启动时统计清零，停止后保留最终统计。 */
int vs_vehicle_event_get_stats(vs_vehicle_event_stats_t *out);

#ifdef __cplusplus
}
#endif
#endif
