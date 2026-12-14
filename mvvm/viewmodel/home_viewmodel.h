#ifndef HOME_VIEWMODEL_H
#define HOME_VIEWMODEL_H
#include "../model/vehicle_model.h"
typedef struct home_viewmodel home_viewmodel_t;
typedef void (*home_viewmodel_changed_t)(const home_viewmodel_t *vm, void *context);
/** 页面持有的纯 C 状态；start/stop 和回调仅在 UI 消费线程调用。
 *  初始化为零，start 成功同步交付首次快照，stop 后不再调用页面。 */
typedef struct home_viewmodel {
    uint32_t subscription;
    int32_t speed;
    int32_t battery;
    int32_t unit;
    /** odometer/trip 为已按 unit 换算的米等价值，显示时除以 1000。 */
    double odometer;
    double trip;
    vs_datetime_t clock;
    bool clock_valid;
    bool navigation_active;
    bool navigation_valid;
    vs_navigation_t navigation;
    char navigation_distance[32];
    bool signals[12];
    home_viewmodel_changed_t changed;
    void *context;
} home_viewmodel_t;
/** vm/changed 非空；context 为借用指针，存活至 stop。成功 0，失败负 errno。 */
int home_viewmodel_start(home_viewmodel_t *vm, home_viewmodel_changed_t changed, void *context);
/** 注销本页面订阅；vm 可为空，重复停止无副作用。 */
void home_viewmodel_stop(home_viewmodel_t *vm);
/** 导航源数据变更后任意线程调用，post 后由 UI 线程读取真实 VS 快照。
 *  成功 0，队列满返回负 errno；调用方应在失败后重提，不创建重试 timer。 */
int home_viewmodel_navigation_changed(void);
#endif
