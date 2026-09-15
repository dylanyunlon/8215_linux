/**
 * @file notify.c
 * @brief 消息通知服务核心(module/notify) -- 消息池 + 环形队列 + 优先级（占位）
 *
 * 各模块 notify_post() -> 池分配 -> 按优先级插入环形队列(高优前置/置顶)。
 * 消费: UI 拉取 notify_pull() 或订阅回调; 消息含 TTL(默认5s), 可
 * notify_cleanup_expired() 兜底清理超时项。CALL 于调用方上下文, 不开线程。
 * 优先级策略: 高优先(CRIT)插队到队首; 同优先级 FIFO(ts 序)。
 * [TODO] 多订阅 / 系统通知栈 / 与车型关联 — 占位阶段单订阅。
 */
#include "notify.h"
#include "mw_log.h"
#include "mw_lock.h"
#include "osal.h"
#include <string.h>

#if MW_NOTIFY_ENABLE

#define NOTIFY_QUEUE_LEN MW_NOTIFY_QUEUE_LEN

static notify_msg_t  s_q[NOTIFY_QUEUE_LEN];
static uint16_t      s_head, s_cnt;              /* 环形: head=队首, cnt=占用 */
static uint32_t      s_seq = 1;
static notify_cb_t   s_cb = NULL;
static osal_mutex_t  g_lock = OSAL_MUTEX_INIT;

int notify_is_started(void) { return 1; }

int notify_subscribe(notify_cb_t cb) {
    osal_mutex_lock(&g_lock);
    s_cb = cb;
    osal_mutex_unlock(&g_lock);
    return 0;
}

int notify_pending_count(void) {
    int c;
    osal_mutex_lock(&g_lock); c = s_cnt; osal_mutex_unlock(&g_lock);
    return c;
}

int notify_pull(notify_msg_t* out) {
    if (!out) return 0;
    osal_mutex_lock(&g_lock);
    if (s_cnt == 0) { osal_mutex_unlock(&g_lock); return 0; }
    *out = s_q[s_head];
    s_head = (uint16_t)((s_head + 1) % NOTIFY_QUEUE_LEN);
    s_cnt--;
    notify_cb_t cb = s_cb;
    osal_mutex_unlock(&g_lock);
    if (cb) cb(out);
    return 1;
}

int notify_cleanup_expired(void) {
    uint32_t now = (uint32_t)osal_tick_ms();
    uint32_t cleared = 0;
    osal_mutex_lock(&g_lock);
    /* 队首超时移除(近似: 只清队首及后续连续超时; 优先级队列非完全有序, 够占位) */
    while (s_cnt > 0) {
        uint16_t idx = s_head;
        uint32_t elapsed = now - s_q[idx].ts_ms;
        if (elapsed >= s_q[idx].ttl_ms) {
            s_head = (uint16_t)((s_head + 1) % NOTIFY_QUEUE_LEN);
            s_cnt--; cleared++;
        } else {
            break;
        }
    }
    osal_mutex_unlock(&g_lock);
    return (int)cleared;
}

/* ---- 插入环队: 按优先级(高优置队首) + 同优 FIFO ---- */
static void enqueue(notify_msg_t* m) {
    if (s_cnt == NOTIFY_QUEUE_LEN) return;      /* 满: 调用方已判断 */
    int pos = s_cnt;                            /* 默认队尾 */
    /* 从队首找第一个优先级 < m->prio 的位置, 插其前 */
    for (int i = 0; i < s_cnt; i++) {
        uint16_t idx = (uint16_t)((s_head + i) % NOTIFY_QUEUE_LEN);
        if (s_q[idx].prio < m->prio) { pos = i; break; }
    }
    /* 腾位: 队尾->pos 逐个后移 */
    for (int i = s_cnt; i > pos; i--) {
        uint16_t to  = (uint16_t)((s_head + i) % NOTIFY_QUEUE_LEN);
        uint16_t fr  = (uint16_t)((s_head + i - 1) % NOTIFY_QUEUE_LEN);
        s_q[to] = s_q[fr];
    }
    uint16_t at = (uint16_t)((s_head + pos) % NOTIFY_QUEUE_LEN);
    s_q[at] = *m;
    s_cnt++;
}

int notify_post(notify_src_e src, notify_prio_e prio,
                const char* text, uint32_t ttl_ms) {
    if (!text) return -1;
    if (src >= NOTIFY_SRC_MAX) src = NOTIFY_SRC_SYSTEM;
    if (prio >= NOTIFY_PRIO_MAX) prio = NOTIFY_PRIO_NORMAL;
    if (ttl_ms == 0) ttl_ms = MW_NOTIFY_TTL_MS_DEFAULT;

    osal_mutex_lock(&g_lock);
    if (s_cnt == NOTIFY_QUEUE_LEN) {
        osal_mutex_unlock(&g_lock);
        mw_log_warn("[notify] queue full, drop\n");
        return 1;                              /* 队列满丢弃 */
    }
    notify_msg_t m;
    m.src = src; m.prio = prio;
    m.seq = s_seq++;
    m.ts_ms = (uint32_t)osal_tick_ms();
    m.ttl_ms = ttl_ms;
    strncpy(m.text, text, MW_NOTIFY_TEXT_MAX - 1);
    m.text[MW_NOTIFY_TEXT_MAX - 1] = '\0';
    enqueue(&m);
    osal_mutex_unlock(&g_lock);
    return 0;
}

int notify_init(void) {
    osal_mutex_lock(&g_lock);
    s_head = s_cnt = 0; s_seq = 1; s_cb = NULL;
    osal_mutex_unlock(&g_lock);
    mw_log_info("[notify] init ok, queue=%u\n", (unsigned)NOTIFY_QUEUE_LEN);
    return 0;
}

int notify_deinit(void) {
    osal_mutex_lock(&g_lock);
    s_head = s_cnt = 0;
    osal_mutex_unlock(&g_lock);
    return 0;
}

#endif /* MW_NOTIFY_ENABLE */