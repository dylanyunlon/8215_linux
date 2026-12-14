#ifndef VS_SETTINGS_INTERNAL_H
#define VS_SETTINGS_INTERNAL_H

#include "vs_settings.h"

/** 后端只接收已校验的键和值；禁止应用直接调用。 */
int vs_backend_setting_read(vs_setting_e key, int32_t *out);
int vs_backend_setting_write(vs_setting_e key, int32_t value);

/** 消费线程关闭服务时清空订阅与待派发值；不能从订阅回调调用。 */
void vs_settings_events_reset(void);

#endif
