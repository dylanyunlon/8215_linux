#ifndef VS_DATETIME_INTERNAL_H
#define VS_DATETIME_INTERNAL_H

/** 消费线程销毁服务时清空时间观察者和采样缓存；不可从回调调用。 */
void vs_datetime_events_reset(void);

#endif
