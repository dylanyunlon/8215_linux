#ifndef STATUSBAR_VIEWMODEL_H
#define STATUSBAR_VIEWMODEL_H

#include "../model/vehicle_model.h"
#include <stdbool.h>
#include <stdint.h>

/** 状态栏展示语义，不对应控件 ID。 */
typedef enum {
    STATUSBAR_GPS = 0,
    STATUSBAR_BLUETOOTH,
    STATUSBAR_HIGH_BEAM,
    STATUSBAR_LOW_BEAM,
    STATUSBAR_TURN_LEFT,
    STATUSBAR_TURN_RIGHT,
    STATUSBAR_AUTO_HEADLIGHT,
    STATUSBAR_BRAKE,
    STATUSBAR_POSITION_LIGHT,
    STATUSBAR_PARKING,
    STATUSBAR_INDICATOR_COUNT
} statusbar_indicator_t;

/** 脏位对应展示属性组；指示灯使用低 10 位，首次创建全量呈现。 */
enum {
    STATUSBAR_DIRTY_CELLULAR = 1u << 10,
    STATUSBAR_DIRTY_WIFI = 1u << 11,
    STATUSBAR_DIRTY_SPEED = 1u << 12,
    STATUSBAR_DIRTY_CLOCK = 1u << 13,
    STATUSBAR_DIRTY_CENTER = 1u << 14,
    STATUSBAR_DIRTY_ALL = (1u << 15) - 1
};

/** 变更通知在 VS 的 UI 消费线程同步执行，只提示消费 dirty。
 *  context 为调用方所有；回调不能销毁 ViewModel 或重入服务派发。 */
typedef void (*statusbar_changed_cb_t)(void *context);

/** ViewModel 及展示状态由 View 持有；所有操作在同一 UI 消费线程串行执行。
 *  不含 LVGL 类型、节点 ID 或资源路径；停止订阅后方可释放实例。 */
typedef struct {
    const vehicle_model_t *model; /**< 借用共享快照，订阅期间有效。 */
    bool indicators[STATUSBAR_INDICATOR_COUNT];
    uint8_t cellular_level; /**< 展示格数，0..4。 */
    uint8_t wifi_level;
    bool ready;      /**< 实际 READY 信号的展示值，独立于中心区域选择。 */
    bool show_speed; /**< 与 READY 互斥。 */
    char speed_text[32];
    char clock_text[6]; /**< HH:MM；时间读取失败保留上一有效值。 */
    uint32_t dirty;     /**< 仅展示值改变时置位，由 take_dirty 消费。 */
    uint32_t model_subscription;
    statusbar_changed_cb_t changed;
    void *context;
    bool started;
} statusbar_viewmodel_t;

/** 初始化未启动实例；vm 非空。默认选择 READY 区域，实际亮灭取决于信号；初次展示全部置脏。 */
void statusbar_viewmodel_init(statusbar_viewmodel_t *vm);
/** 先订阅后读取首次快照；成功后仅依靠通知更新，不创建定时器或线程。
 *  vm 非空，changed 可空；成功 0，失败返回服务错误并回滚全部订阅。
 *  重复启动返回负 errno，首次快照完成前不回调 changed。 */
int statusbar_viewmodel_start(statusbar_viewmodel_t *vm, statusbar_changed_cb_t changed,
                              void *context);
/** 先停止服务订阅，再释放 View；幂等，vm 非空。 */
void statusbar_viewmodel_stop(statusbar_viewmodel_t *vm);
/** 取得并清除待呈现脏位；vm 非空，只有 UI 消费线程调用。 */
uint32_t statusbar_viewmodel_take_dirty(statusbar_viewmodel_t *vm);
/** READY/速度显示命令；仅实际变化时置脏及通知，vm 非空。 */
void statusbar_viewmodel_set_speed_visible(statusbar_viewmodel_t *vm, bool visible);

#endif
