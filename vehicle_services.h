#ifndef __VEHICLE_SERVICES_H__
#define __VEHICLE_SERVICES_H__

/**
 * @file vehicle_services.h
 * @brief 车机服务层 —— 应用侧唯一的中间件门面（facade）
 *
 * 本层是 application 与中间件(lib_mw)之间唯一的交互边界：application
 * 不直接引用任何 <mw/xxx.h>，中间件引导、数据订阅、读写全部封装在此，
 * 将中间件数据交互隔离在 vehicle_services 内部。
 *
 * 职责：
 *   - 引导中间件：vs_init() 内部调用 mw_init()，拉起 osal/定时器/条件模块
 *     （如 CAN 收发线程、看门狗等），应用无需关心；
 *   - 数据订阅/映射：注册 vehicle_param 变更回调并转发给 UI 订阅者；
 *   - 稳定访问接口：vs_get/vs_set 封装车辆数据读写，UI 只依赖本层。
 *
 * 用法（application_init 第一行调用，仅此一处）：
 *   vs_init();                       // 引导中间件 + 注册 vehicle_param 变更回调
 *   vs_set_change_cb(my_ui_cb);      // UI 订阅数据变更
 *   int32_t spd = vs_get(VEH_SPEED_CURRENT);   // 读当前值
 *   vs_set(VEH_DRIVE_MODE, 1);       // 写回
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/** UI 侧变更回调。注意：在 vehicle_param 回调线程上下文执行，须快速返回，
 *  只做存值/置脏，禁止 UI 操作、阻塞或注销本回调。 */
typedef void (*vs_change_cb_t)(int id, int32_t value);

/** 初始化：引导中间件(mw_init，仅首次)并注册 vehicle_param 变更回调。
 *  幂等。返回 0=成功，-1=中间件启动失败。 */
int vs_init(void);

/** 注销：释放回调（可重复调用）。 */
void vs_deinit(void);

/** 订阅变更：单订阅者，后注册覆盖；cb=NULL 注销。 */
void vs_set_change_cb(vs_change_cb_t cb);

/** 读当前车辆数据（等价 vehicle_get_data）。 */
int32_t vs_get(int id);

/** 写车辆数据（等价 vehicle_set_data，值变化时触发 change 派发）。 */
void vs_set(int id, int32_t value);

#ifdef __cplusplus
}
#endif
#endif /* __VEHICLE_SERVICES_H__ */
