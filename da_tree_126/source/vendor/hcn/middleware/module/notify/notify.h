#ifndef __NOTIFY_H__
#define __NOTIFY_H__

/**
 * @file notify.h
 * @brief 消息通知服务(module/notify) -- 公开 API（占位框架）
 *
 * 定位《产品功能清单SoC端分析与中间件实现规划》P1#8: 底部消息提示 5s 后消失;
 * 系统/功能/生态消息分类。统一消息队列(来源+优先级)+5s 展示策略。
 *
 * 占位约定(本阶段):
 *   - 各业务模块调用 notify_post() 投递, 本模块维护消息池+环形队列+优先级;
 *   - 消费端(UI)经 notify_pull()/notify_subscribe() 取走显示, 5s 消失由 UI
 *     负责; 消息携带 TTL=5s 语义 + notify_cleanup_expired() 作模块侧兜底;
 *   - 不做具体 UI 栈, 不发系统通知。
 */
#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "dev_config.h"

/* ---- 消息来源分类 ---- */
typedef enum {
    NOTIFY_SRC_SYSTEM = 0,   /* 系统(升级/存储/网络) */
    NOTIFY_SRC_FUNC,         /* 功能(故障/报警/音效联动) */
    NOTIFY_SRC_BUSINESS,     /* 生态(天气/消息推送)      */
    NOTIFY_SRC_MAX
} notify_src_e;

/* ---- 优先级(同音效分级, 值大优先展示) ---- */
typedef enum {
    NOTIFY_PRIO_LOW = 0,
    NOTIFY_PRIO_NORMAL,
    NOTIFY_PRIO_HIGH,
    NOTIFY_PRIO_CRIT,        /* 故障/报警, 强制置顶 */
    NOTIFY_PRIO_MAX
} notify_prio_e;

/* ---- 消息 ---- */
typedef struct {
    notify_src_e  src;
    notify_prio_e prio;
    uint32_t      seq;              /* 递增序号(去重/顺序) */
    uint32_t      ts_ms;            /* 投递时刻(osal_tick_ms) */
    uint32_t      ttl_ms;           /* 展示时长(默认 5s)     */
    char          text[MW_NOTIFY_TEXT_MAX];
} notify_msg_t;

/* ---- 消费回调(UI): 收到一条消息, 负责显示+5s 后隐藏; 须秒返 ---- */
typedef void (*notify_cb_t)(const notify_msg_t* m);

#if MW_NOTIFY_ENABLE

/* ---- 生命周期 ---- */
int notify_init(void);
int notify_deinit(void);

/** 投递一条消息(text 截断至 MW_NOTIFY_TEXT_MAX-1)。返回 0=入队, 1=队列满丢弃。 */
int notify_post(notify_src_e src, notify_prio_e prio,
                const char* text, uint32_t ttl_ms);

/* ---- 订阅消费(单订阅; 重复设置覆盖) ---- */
int notify_subscribe(notify_cb_t cb);

/** 消费端逐条取出(UI 拉取); 返回 1=有条目, 0=空。 */
int notify_pull(notify_msg_t* out);

/** 清理已超时(tick-ts>=ttl)的消息——占位 5s 策略模块侧兜底; 返回清理数。 */
int notify_cleanup_expired(void);

/** 当前缓存条目数(调试)。 */
int notify_pending_count(void);

#else /* MW_NOTIFY_ENABLE=0: 空转内联桩 */
static inline int notify_init(void){return -1;}
static inline int notify_deinit(void){return 0;}
static inline int notify_post(notify_src_e s, notify_prio_e p, const char* t, uint32_t ttl){(void)s;(void)p;(void)t;(void)ttl;return -1;}
static inline int notify_subscribe(notify_cb_t cb){(void)cb;return -1;}
static inline int notify_pull(notify_msg_t* o){(void)o;return 0;}
static inline int notify_cleanup_expired(void){return 0;}
static inline int notify_pending_count(void){return 0;}
#endif /* MW_NOTIFY_ENABLE */

#ifdef __cplusplus
}
#endif
#endif /* __NOTIFY_H__ */