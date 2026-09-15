/**
 * @file voice_core.c
 * @brief 在线语音指令模块核心(module/voice) -- 串口接收 + 语义化分发（占位）
 *
 * 接收线程模型(OSAL, 仿 coms_core 单线简化):
 *   rx_thread  经 hal_uart 逐字节读, 按 '\r'/'\n' 分帧得操作码行
 *              -> 行缓冲 trimmed -> voice_cmd_find 查语义表
 *              -> log + voice_event_cb 抛宿主(不执行具体功能)
 * 占位: 不开 tx/mq 多线程; 自检判 rx 线程 tick 存活。
 * [TODO] 对接到 vehicle_services/各功能模块后, 再于此做 handler 分发。
 */
#include "voice.h"
#include "voice_cmd.h"
#include "osal.h"
#include "mw_log.h"
#include "mw_pthread.h"
#include "mw_modules.h"
#include "hal_uart.h"
#include <string.h>
#include <ctype.h>

#if MW_VOICE_ENABLE

#define VOICE_SELFCHECK_IDLE_MS 1000u
#define VOICE_READ_TMO_MS        100u    /* 单字节读超时(驱动 tick/自检) */
#define VOICE_LINE_MAX           (MW_VOICE_ID_MAX_LEN + 4u) /* ID+分隔符等余量 */

static hal_uart_t* g_uart = NULL;
static volatile int g_running = 0;
static volatile uint32_t g_tick_rx = 0;

/* ---- 事件回调 ---- */
static osal_mutex_t g_cb_lock = OSAL_MUTEX_INIT;
static voice_event_cb_t s_event_cb = NULL;

/* ---- 统计 ---- */
static voice_stats_t g_stats;
static osal_mutex_t g_stats_lock = OSAL_MUTEX_INIT;

#define VOICE_STAT_LOG_PERIOD_MS 5000u
static uint32_t s_log_stat_ms = 0;
static void stat_bump(uint32_t* cnt, const char* what) {
    osal_mutex_lock(&g_stats_lock);
    uint32_t total = ++(*cnt);
    osal_mutex_unlock(&g_stats_lock);
    if (what) {
        uint32_t now = (uint32_t)osal_tick_ms();
        if (s_log_stat_ms == 0 || now - s_log_stat_ms >= VOICE_STAT_LOG_PERIOD_MS) {
            s_log_stat_ms = now;
            mw_log_warn("[voice] %s (total=%u)\n", what, (unsigned)total);
        }
    }
}

int voice_is_started(void) { return g_running; }

int voice_set_event_cb(voice_event_cb_t cb) {
    osal_mutex_lock(&g_cb_lock);
    s_event_cb = cb;
    osal_mutex_unlock(&g_cb_lock);
    return 0;
}

int voice_get_stats(voice_stats_t* out) {
    if (!out) return -1;
    osal_mutex_lock(&g_stats_lock);
    *out = g_stats;
    osal_mutex_unlock(&g_stats_lock);
    return 0;
}

/* ---- 占位下发(同步 write, 未开 tx 线程) ---- */
int voice_send_raw(const char* bytes, int len) {
    if (!bytes || len <= 0) return -1;
    osal_mutex_lock(&g_cb_lock);
    if (!g_uart) { osal_mutex_unlock(&g_cb_lock); return -1; }
    int r = hal_uart_write(g_uart, (const uint8_t*)bytes, len, 100);
    osal_mutex_unlock(&g_cb_lock);
    return r;
}

/** 一行操作码: trim 空白后查表语义化。 */
static void process_line(char* line, int len) {
    while (len > 0 && isspace((unsigned char)line[len - 1])) line[--len] = '\0';
    char* s = line;
    while (*s && isspace((unsigned char)*s)) { s++; len--; }
    if (len <= 0) { stat_bump(&g_stats.bad_line, NULL); return; }

    const voice_cmd_t* cmd = voice_cmd_find(s, len);
    if (!cmd) {
        stat_bump(&g_stats.cmd_unknown,
                  "voice opcode not in table, ignore");
        return;
    }
    osal_mutex_lock(&g_stats_lock);
    g_stats.cmd_ok++;
    osal_mutex_unlock(&g_stats_lock);

    /* 占位: 仅日志 + 事件回调, 不执行具体功能 */
    mw_log_info("[voice] %s(%s) prio=%c -> %s\n",
                cmd->id, cmd->domain, cmd->prio, cmd->intent);
    voice_event_cb_t cb;
    { osal_mutex_lock(&g_cb_lock); cb = s_event_cb; osal_mutex_unlock(&g_cb_lock); }
    if (cb) cb(cmd, s);
}

static void* rx_thread(void* arg) {
    (void)arg;
    char line[VOICE_LINE_MAX];
    int n = 0;
    mw_log_info("[voice] rx thread start\n");
    while (g_running) {
        g_tick_rx = osal_tick_ms();
        if (!g_uart) { osal_delay_ms(VOICE_READ_TMO_MS); continue; }
        uint8_t c;
        int r = hal_uart_read(g_uart, &c, 1, VOICE_READ_TMO_MS);
        if (r != 1) continue;                 /* 超时/无数据 */
        osal_mutex_lock(&g_stats_lock);
        g_stats.rx_bytes++;
        osal_mutex_unlock(&g_stats_lock);
        if (c == '\r' || c == '\n') {
            if (n > 0) { process_line(line, n); osal_mutex_lock(&g_stats_lock); g_stats.lines_ok++; osal_mutex_unlock(&g_stats_lock); }
            n = 0;
        } else if (n < (int)sizeof(line) - 1) {
            line[n++] = (char)c;              /* 超长则丢弃该行余下, 等结束符 */
        }
    }
    mw_log_info("[voice] rx thread exit\n");
    return NULL;
}

static int voice_selfcheck(void) {
    if (!g_running) return -1;
    return ((uint32_t)osal_tick_ms() - g_tick_rx < VOICE_SELFCHECK_IDLE_MS) ? 0 : -1;
}

int voice_init(void) {
    if (g_running) return 0;
    if (!MW_VOICE_UART_DEV[0]) {             /* 占位: 未配置串口时不启动 */
        mw_log_warn("[voice] UART dev not set, voice disabled\n");
        return -1;
    }
    g_tick_rx = (uint32_t)osal_tick_ms();
    g_running = 1;

    g_uart = hal_uart_open(MW_VOICE_UART_DEV);
    if (g_uart &&
        hal_uart_setup(g_uart, MW_VOICE_UART_BAUD, MW_VOICE_UART_BITS,
                       MW_VOICE_UART_PARITY, MW_VOICE_UART_STOPS,
                       MW_VOICE_UART_FLOWCTL) != 0) {
        hal_uart_close(g_uart);
        g_uart = NULL;
    }
    if (!g_uart) {
        mw_log_warn("[voice] uart %s open fail, send path inactive\n",
                    MW_VOICE_UART_DEV);
        /* 仍拉起线程: rx 通过懒打开展开; 打不开则自检判活 */
    }

    if (mw_pthread_create("voice_rx", NULL, rx_thread) != 0) {
        g_running = 0;
        if (g_uart) { hal_uart_close(g_uart); g_uart = NULL; }
        return -1;
    }
    mw_module_register_check(MW_MOD_VOICE, voice_selfcheck);
    mw_log_info("[voice] init ok, dev=%s\n", MW_VOICE_UART_DEV);
    return 0;
}

int voice_deinit(void) {
    if (!g_running) return 0;
    g_running = 0;
    osal_delay_ms(300);                      /* 等 rx 线程退出(读超时~100ms) */
    osal_mutex_lock(&g_cb_lock);
    if (g_uart) { hal_uart_close(g_uart); g_uart = NULL; }
    osal_mutex_unlock(&g_cb_lock);
    return 0;
}

#endif /* MW_VOICE_ENABLE */