#ifndef VS_SIGNAL_INTERNAL_H
#define VS_SIGNAL_INTERNAL_H

#include "vs_signal.h"

/** 平台内部入口；由 VS 引导调用，不能作为应用 API。start 幂等，stop 清空待派发值。 */
void vs_signal_runtime_start(void);
void vs_signal_runtime_stop(void);

/** 来源线程只投递状态，不执行应用回调；服务未启动时丢弃投递。 */
void vs_signal_publish(vs_signal_e id, int32_t value);

/** 设备与 PC 各实现一个读取适配；out 非空且 ID 已经由公共层校验。 */
int vs_backend_signal_read(vs_signal_e id, int32_t *out);

#endif
