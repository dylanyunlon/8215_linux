/**
 * @brief dualarm_core.c -- ARM2 核间通信框架核心
 *
 * 负责: 静态消息池、RX/解析/TX 三线、传输句柄(hal_dualarm)、生命周期与自检。
 * 消息语义由 dualarm_parse.c(解析分发)与 dualarm_send.c(下发组帧)承载;
 * 本文件只做"无语义"的搬运与编排(仿 coms_core 范式)。
 *
 * 线程模型(OSAL):
 *   rx_thread   hal_dualarm_recv(配置 module, 超时轮询) -> 池分配 -> rx_mq
 *               (MW_ARM2_COM_RX_MODULE=0xFF 哨兵模式下只刷新 tick, 不收)
 *   parse_thread rx_mq(100ms 超时轮询) -> dualarm_parse_dispatch() -> 池归还
 *   tx_thread    tx_mq(100ms 超时轮询) -> hal_dualarm_send -> 池归还
 * 关停: g_running=0 后各线程最迟 ~100ms 自退; deinit 等 done 信号后销毁队列。
 *
 * 不做心跳/握手: ARM2 心跳由内核 arm2system_service 300ms kthread 承担,
 *   中间件不重复(否则双心跳)。
 */
#include "dualarm_core.h"
#include "dualarm.h"
#include "osal.h"
#include "mw_log.h"
#include "mw_pthread.h"
#include "mw_modules.h"
#include <string.h>
#include <stdlib.h>

#if MW_ARM2_COM_ENABLE

#define DUALARM_SELFCHECK_IDLE_MS 1000u  /* 线程心跳判活阈值 */
#define DUALARM_RX_TMO_MS         MW_ARM2_COM_RECV_TIMEOUT_MS
#define DUALARM_MQ_POLL_MS        100u    /* parse/tx 队列轮询超时(可退出) */

/* ---- 静态消息池线程安全: Linux 静态 pthread mutex ---- */
static osal_mutex_t g_pool_lock = OSAL_MUTEX_INIT;
static dualarm_msg_t g_pool[MW_ARM2_COM_MSG_POOL_SIZE];
static uint16_t g_free_stack[MW_ARM2_COM_MSG_POOL_SIZE];
static uint16_t g_free_top = 0;
static int g_pool_inited = 0;

static void pool_init(void) {
    g_free_top = 0;
    for (int i = (int)MW_ARM2_COM_MSG_POOL_SIZE - 1; i >= 0; i--) {
        g_free_stack[g_free_top++] = (uint16_t)i;
    }
    g_pool_inited = 1;
}

dualarm_msg_t* dualarm_pool_alloc(void) {
    dualarm_msg_t* msg = NULL;
    osal_mutex_lock(&g_pool_lock);
    if (!g_pool_inited) pool_init();
    if (g_free_top > 0) {
        msg = &g_pool[g_free_stack[--g_free_top]];
    }
    osal_mutex_unlock(&g_pool_lock);
    return msg;
}

void dualarm_pool_free(dualarm_msg_t* msg) {
    if (!msg) return;
    if (msg < &g_pool[0] || msg >= &g_pool[MW_ARM2_COM_MSG_POOL_SIZE]) {
        mw_log_error("[dualarm] pool free bad ptr\n");
        return;
    }
    osal_mutex_lock(&g_pool_lock);
    if (g_free_top < MW_ARM2_COM_MSG_POOL_SIZE) {
        g_free_stack[g_free_top++] = (uint16_t)(msg - &g_pool[0]);
    }
    osal_mutex_unlock(&g_pool_lock);
}

/* ---- 运行统计 ---- */
static dualarm_stats_t g_stats;
static osal_mutex_t g_stats_lock = OSAL_MUTEX_INIT;
static uint32_t s_log_rx_drop, s_log_tx_drop, s_log_tx_fail, s_log_pool;
#define DUALARM_STAT_LOG_PERIOD_MS 5000u

static void stat_bump(uint32_t* cnt, uint32_t* last_log_ms, const char* what) {
    osal_mutex_lock(&g_stats_lock);
    uint32_t total = ++(*cnt);
    osal_mutex_unlock(&g_stats_lock);
    if (what) {
        uint32_t now = (uint32_t)osal_tick_ms();
        if (*last_log_ms == 0 ||
            now - *last_log_ms >= DUALARM_STAT_LOG_PERIOD_MS) {
            *last_log_ms = now;
            mw_log_warn("[dualarm] %s (total=%u)\n", what, (unsigned)total);
        }
    }
}

int dualarm_get_stats(dualarm_stats_t* out) {
    if (!out) return -1;
    osal_mutex_lock(&g_stats_lock);
    *out = g_stats;
    osal_mutex_unlock(&g_stats_lock);
    return 0;
}

/* ==================== 传输 / 线程 ==================== */
static hal_dualarm_t* g_transport = NULL;
static osal_mq_t* g_rx_mq = NULL;
static osal_mq_t* g_tx_mq = NULL;
static volatile int g_running = 0;
static volatile uint32_t g_tick_rx = 0;
static volatile uint32_t g_tick_parse = 0;
static volatile uint32_t g_tick_tx = 0;
static osal_sem_t* g_done = NULL;

hal_dualarm_t* dualarm_transport_get(void) { return g_transport; }

static void transport_close(hal_dualarm_t* h) {
    hal_dualarm_close(h);
}

static int transport_open(void) {
    if (g_transport) transport_close(g_transport);
    g_transport = hal_dualarm_open(MW_ARM2_COM_DEV);
    if (!g_transport) return -1;
    return 0;
}

/* ---- 发送入口 ---- */
int dualarm_send_frame(uint32_t module, uint32_t msg_id,
                       uint32_t p2, uint32_t p3, uint32_t p4) {
    if (!g_tx_mq || !g_running) return -1;

    dualarm_msg_t* msg = dualarm_pool_alloc();
    if (!msg) {
        stat_bump(&g_stats.pool_empty, &s_log_pool,
                  "pool empty, tx frame dropped");
        return -1;
    }
    msg->msg.header = DUALARM_MSG_COMBINE(module, msg_id);
    msg->msg.p2 = p2; msg->msg.p3 = p3; msg->msg.p4 = p4;

    dualarm_msg_t* p = msg;
    if (osal_mq_send(g_tx_mq, &p, 0) != OSAL_OK) {
        dualarm_pool_free(msg);
        stat_bump(&g_stats.tx_drop, &s_log_tx_drop,
                  "tx queue full, frame dropped");
        return -1;
    }
    return 0;
}

/* ---- 线程 ---- */
static void* rx_thread(void* arg) {
    (void)arg;
    mw_log_info("[dualarm] rx thread start (module=0x%02x)\n",
                (unsigned)MW_ARM2_COM_RX_MODULE);
    while (g_running) {
        g_tick_rx = osal_tick_ms();
        if (MW_ARM2_COM_RX_MODULE == DUALARM_RX_MODULE_NONE) {
            /* 哨兵模式: 无自由 group, 不收, 只保活(等 P1 arm2com) */
            osal_delay_ms(DUALARM_MQ_POLL_MS);
            continue;
        }
        if (!g_transport) { osal_delay_ms(DUALARM_MQ_POLL_MS); continue; }
        hal_dualarm_msg_t m;
        if (hal_dualarm_recv(g_transport, MW_ARM2_COM_RX_MODULE, &m,
                             DUALARM_RX_TMO_MS) == 0) {
            dualarm_msg_t* msg = dualarm_pool_alloc();
            if (msg) {
                msg->msg = m;
                dualarm_msg_t* p = msg;
                if (osal_mq_send(g_rx_mq, &p, 0) != OSAL_OK) {
                    dualarm_pool_free(msg);
                    stat_bump(&g_stats.rx_drop, &s_log_rx_drop,
                              "rx queue full, msg dropped");
                }
                stat_bump(&g_stats.frames_ok, NULL, NULL);
            } else {
                stat_bump(&g_stats.pool_empty, &s_log_pool,
                          "pool empty, rx msg dropped");
            }
        }
        if (!g_running) break;
    }
    if (g_done) osal_sem_post(g_done);
    mw_log_info("[dualarm] rx thread exit\n");
    return NULL;
}

static void* parse_thread(void* arg) {
    (void)arg;
    mw_log_info("[dualarm] parse thread start\n");
    while (g_running) {
        g_tick_parse = osal_tick_ms();
        dualarm_msg_t* msg = NULL;
        if (osal_mq_recv(g_rx_mq, &msg, DUALARM_MQ_POLL_MS) != OSAL_OK) continue;
        dualarm_parse_dispatch(&msg->msg);
        dualarm_pool_free(msg);
    }
    if (g_done) osal_sem_post(g_done);
    mw_log_info("[dualarm] parse thread exit\n");
    return NULL;
}

static void* tx_thread(void* arg) {
    (void)arg;
    mw_log_info("[dualarm] tx thread start\n");
    while (g_running) {
        g_tick_tx = osal_tick_ms();
        dualarm_msg_t* msg = NULL;
        if (osal_mq_recv(g_tx_mq, &msg, DUALARM_MQ_POLL_MS) != OSAL_OK) continue;
        if (hal_dualarm_send(g_transport, &msg->msg, 100) != 0) {
            stat_bump(&g_stats.tx_fail, &s_log_tx_fail, "tx send fail");
        }
        dualarm_pool_free(msg);
    }
    if (g_done) osal_sem_post(g_done);
    mw_log_info("[dualarm] tx thread exit\n");
    return NULL;
}

/* ---- 自检 ---- */
static int dualarm_selfcheck(void) {
    if (!g_running) return -1;
    uint32_t now = (uint32_t)osal_tick_ms();
    return (now - g_tick_rx < DUALARM_SELFCHECK_IDLE_MS &&
            now - g_tick_parse < DUALARM_SELFCHECK_IDLE_MS &&
            now - g_tick_tx < DUALARM_SELFCHECK_IDLE_MS) ? 0 : -1;
}

static void mq_drain_to_pool(osal_mq_t* mq) {
    dualarm_msg_t* msg;
    while (osal_mq_recv(mq, &msg, 0) == OSAL_OK && msg) dualarm_pool_free(msg);
}

/* ---- 生命周期 ---- */
int dualarm_is_started(void) { return g_running; }

int dualarm_init(void) {
    if (g_running) return 0;

    osal_mutex_lock(&g_pool_lock);
    pool_init();
    osal_mutex_unlock(&g_pool_lock);

    g_rx_mq = osal_mq_create(sizeof(dualarm_msg_t*), MW_ARM2_COM_RX_QUEUE_LEN);
    g_tx_mq = osal_mq_create(sizeof(dualarm_msg_t*), MW_ARM2_COM_QUEUE_LEN);
    if (!g_rx_mq || !g_tx_mq) {
        mw_log_error("[dualarm] mq create fail\n");
        goto fail;
    }
    g_done = osal_sem_create(0, 4);
    if (!g_done) goto fail;

    if (transport_open() != 0) {
        mw_log_warn("[dualarm] transport open fail(%s), send path inactive\n",
                    MW_ARM2_COM_DEV);
        /* send 路径不可用仍拉起线程: rx 哨兵保活, 调用方 send 会 stat tx_fail */
    }

    g_tick_rx = g_tick_parse = g_tick_tx = osal_tick_ms();
    g_running = 1;

    if (mw_pthread_create("dualarm_rx", NULL, rx_thread) != 0) goto fail_thd;
    if (mw_pthread_create("dualarm_parse", NULL, parse_thread) != 0) goto fail_thd;
    if (mw_pthread_create("dualarm_tx", NULL, tx_thread) != 0) goto fail_thd;

    mw_module_register_check(MW_MOD_DUALARM, dualarm_selfcheck);
    mw_log_info("[dualarm] init ok, dev=%s rx_module=0x%02x\n",
                g_transport ? hal_dualarm_name(g_transport) : "(none)",
                (unsigned)MW_ARM2_COM_RX_MODULE);
    return 0;

fail_thd:
    g_running = 0;
    if (g_done) {
        for (int i = 0; i < 3; i++) osal_sem_timedwait(g_done, 300);
        osal_sem_delete(g_done); g_done = NULL;
    }
fail:
    if (g_rx_mq) { mq_drain_to_pool(g_rx_mq); osal_mq_delete(g_rx_mq); g_rx_mq = NULL; }
    if (g_tx_mq) { mq_drain_to_pool(g_tx_mq); osal_mq_delete(g_tx_mq); g_tx_mq = NULL; }
    transport_close(g_transport);
    g_transport = NULL;
    return -1;
}

int dualarm_deinit(void) {
    if (!g_running) return 0;
    g_running = 0;
    if (g_done) {
        for (int i = 0; i < 3; i++) osal_sem_timedwait(g_done, 500);
    }
    if (g_done) { osal_sem_delete(g_done); g_done = NULL; }
    if (g_rx_mq) { mq_drain_to_pool(g_rx_mq); osal_mq_delete(g_rx_mq); g_rx_mq = NULL; }
    if (g_tx_mq) { mq_drain_to_pool(g_tx_mq); osal_mq_delete(g_tx_mq); g_tx_mq = NULL; }
    transport_close(g_transport);
    g_transport = NULL;
    return 0;
}

#endif /* MW_ARM2_COM_ENABLE */
