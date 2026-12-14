#ifndef BT_EVENT_QUEUE_H
#define BT_EVENT_QUEUE_H

#include "bt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * SDK 回调生产、UI poll 消费的加锁事件队列，post/pop 均复制事件值。
 * 队列按需扩容到上限；溢出时普通事件丢弃，PBAP 状态允许淘汰最旧项，计入 dropped_count。
 * post 成功 true，pop 在队列空或输出参数无效时返回 false。
 */
void bt_event_queue_reset(void);
bool bt_event_post(const BtEvent *event);
bool bt_event_pop(BtEvent *event);
size_t bt_event_queue_dropped_count(void);

#ifdef __cplusplus
}
#endif

#endif
