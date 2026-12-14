#ifndef VEHICLE_MODEL_H
#define VEHICLE_MODEL_H

#include "vehicle_services.h"
#include <stdbool.h>
#include <stdint.h>

/** 共享服务快照，生命周期由首个订阅者建立、最后一个订阅者释放。
 *  原始信号以 VS_SIGNAL_* 索引；valid 区分读取失败与有效零值。
 *  不保存控件、资源、格式化文字或 READY/速度互斥等产品显示策略。 */
typedef struct {
    int32_t signals[VS_SIGNAL_COUNT];
    bool valid[VS_SIGNAL_COUNT];
    int32_t unit; /**< 0 公制、1 英制；unit_valid 为 false 时未读取成功。 */
    bool unit_valid;
    vs_datetime_t clock;
    bool clock_valid;
} vehicle_model_t;

typedef enum {
    VEHICLE_MODEL_SIGNAL,
    VEHICLE_MODEL_UNIT,
    VEHICLE_MODEL_CLOCK
} vehicle_model_change_t;

/** 回调在 UI 消费线程同步执行；signal 仅 SIGNAL 事件有效。
 *  model 为共享借用指针，不得修改或在最后一个订阅注销后继续使用。
 *  可在回调内注销，禁止重入 VS 派发。 */
typedef void (*vehicle_model_changed_cb_t)(const vehicle_model_t *model,
                                           vehicle_model_change_t change, vs_signal_e signal,
                                           void *context);

/** 订阅共享 Model，最多 8 个观察者；首次订阅先建立 VS 订阅再读取快照。
 *  cb/out 非空，成功 0 并写入非零句柄；失败返回负错误且回滚订阅。
 *  不补发首次通知；成功后调用 vehicle_model_get() 获取首次快照。
 *  所有接口仅在同一 UI 消费线程调用，不创建线程或定时器。 */
int vehicle_model_subscribe(vehicle_model_changed_cb_t cb, void *context, uint32_t *out);
/** 注销指定观察者；最后一位退出时注销 VS，成功 0，无效句柄返回负 errno。 */
int vehicle_model_unsubscribe(uint32_t subscription);
/** 返回进程内共享只读快照；仅在持有有效订阅期间使用。 */
const vehicle_model_t *vehicle_model_get(void);

#endif
