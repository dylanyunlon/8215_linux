#ifndef HCN_CALL_VIEWMODEL_H
#define HCN_CALL_VIEWMODEL_H
#include <stdbool.h>

/** 全局通话显示状态；UI 线程单例，字符串为 VM 自有副本，无效来源表现为非活动。 */
typedef struct {
    bool active;
    bool incoming;
    char number[64]; /**< 当前号码，UTF-8，含终止符；非活动时为空。 */
    char contact[96]; /**< 当前联系人，UTF-8，含终止符；非活动时为空。 */
} call_viewmodel_t;
typedef void (*call_viewmodel_changed_cb_t)(void *context);

/** UI 线程订阅共享蓝牙模型，不立即回调；成功 0，失败负 errno，重复打开 -EBUSY。
 * context 须覆盖订阅期；成功后 get 读取首帧。BT 未编译返回 -ENODEV。 */
int call_viewmodel_open(call_viewmodel_changed_cb_t callback, void *context);
/** UI 线程注销并清空显示状态，可重复调用；不结束真实通话。 */
void call_viewmodel_close(void);
/** 借用只读缓存，不可释放，仅 UI 线程访问，生命周期至进程结束。 */
const call_viewmodel_t *call_viewmodel_get(void);
/** 转交接听请求，返回 VS 结果；0 为已接收，最终状态等待模型通知；BT 关闭为 -ENODEV。 */
int call_viewmodel_accept(void);
/** 转交挂断请求，返回 VS 结果；0 为已接收，最终状态等待模型通知；BT 关闭为 -ENODEV。 */
int call_viewmodel_hangup(void);
#endif
