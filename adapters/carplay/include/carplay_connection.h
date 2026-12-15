#ifndef CARPLAY_CONNECTION_H
#define CARPLAY_CONNECTION_H

#include "carplayapp_if.h"
#include "cp_event_queue.h"
#include <projection/vs_projection.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 消费线程异步准备 AP 并连接当前蓝牙手机；0 表示受理，失败返回负 errno。 */
int carplay_connection_start(void);
/** 复制缓存值，不初始化 SDK；out 由调用方持有，返回 0 或 -EINVAL。 */
int carplay_connection_snapshot(vs_carplay_snapshot_t *out);
/** 消费线程设置逻辑像素区域，复制输入；连接或视频运行中返回 -EBUSY。 */
int carplay_connection_region(const vs_carplay_region_t *region);
/** 消费线程显示已连接视频或取消显示/连接；0 为受理，视频就绪由事件上报。 */
int carplay_connection_visible(bool visible);
/** 消费线程传入逻辑屏幕触点，内部减去区域原点；返回 0 或负 errno。 */
int carplay_connection_touch(bool pressed, int x, int y);
/** SDK 线程只唤醒准备线程；非空设备 ID 复制到发现集合，不持有传入字符串。 */
void carplay_connection_wake(const char *available_device);
/** GAP 注册回调报告就绪状态并唤醒准备线程；只更新缓存，不调用 SDK 或操作 UI。 */
void carplay_connection_accessory_ready(bool ready);
/** 消费线程处理借用的事件载荷；true 表示已消费，禁止再打开旧全屏页面。 */
bool carplay_connection_event(CarplayApp *app, const CpEvent *event);
/** 消费线程销毁 SDK 前取消并等待准备线程；正常切页不调用此等待接口。 */
void carplay_connection_shutdown(void);

#ifdef __cplusplus
}
#endif
#endif
