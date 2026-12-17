/**
 * @brief coms_core.c -- MCU 通信框架核心
 *
 * 负责：静态消息池、帧编解码、RX/解析/TX 三线、运行时传输选择
 * (UART/SPI)、握手和链路状态、生命周期与自检。协议命令的 payload
 * 语义由 coms_parse.c（解析分发）与 coms_send.c（下发组帧）承载；
 * 本文件只做"无传输语义"的搬运与编排。
 *
 * 线程模型（OSAL，仿 msg_manage worker 范式），按 MW_MCU_COM_TRANSPORT
 * 编译期选定拉起：
 *   UART  rx_thread  读流组帧(头/长/CRC/尾) -> 池分配 -> rx_mq
 *   SPI   spi_rx_thread  门铃GPIO(低有效)或定时 -> 发通用请求帧(0x4000)
 *         -> transact 定长读帧头/帧体 -> 池分配 -> rx_mq
 *         (从机单次最多 MW_MCU_COM_SPI_MAX_FRAMES 帧;
 *          无自主心跳, 首个有效帧即判活)
 *   parse_thread rx_mq(100ms 超时轮询) -> coms_parse_dispatch() -> 池归还
 *   tx_thread    tx_mq(100ms 超时轮询) -> transport->write -> 池归还
 * 关停：g_running=0 后各线程最迟 ~100ms 自退；deinit 等 done 信号 + 再等
 * 一个超时窗口后才销毁队列，避免阻塞在 recv 上的线程访问已删句柄。
 */
#include "coms_core.h"
#include "coms_mcu.h"
#include "osal.h"
#include "mw_log.h"
#include "mw_pthread.h"
#include "mw_modules.h"
#include "hal_uart.h"
#include "hal_spi.h"
#include "hal_gpio.h"
#include "usr_utils.h"
#include <string.h>
#include <stdlib.h>
#ifdef OSAL_OS_LINUX
#include <errno.h>
#include <stdio.h>
#endif

#if MW_MCU_COM_ENABLE

#define COMS_SELFCHECK_IDLE_MS 1000u   /* 线程心跳判活阈值 */
#define COMS_RX_READ_TMO_MS    100u    /* rx 组帧单次读超时 */
#define COMS_MQ_POLL_MS        100u    /* parse/tx 队列轮询超时(可退出) */

/* ---- 静态消息池线程安全：Linux 静态 pthread mutex ---- */
static osal_mutex_t g_pool_lock = OSAL_MUTEX_INIT;
static coms_mcu_msg_t g_pool[MW_MCU_COM_MSG_POOL_SIZE];
static uint16_t g_free_stack[MW_MCU_COM_MSG_POOL_SIZE];
static uint16_t g_free_top = 0;
static int g_pool_inited = 0;

static void pool_init(void) {
    g_free_top = 0;
    for (int i = (int)MW_MCU_COM_MSG_POOL_SIZE - 1; i >= 0; i--) {
        g_free_stack[g_free_top++] = (uint16_t)i;
    }
    g_pool_inited = 1;
}

coms_mcu_msg_t* coms_pool_alloc(void) {
    coms_mcu_msg_t* msg = NULL;
    osal_mutex_lock(&g_pool_lock);
    if (!g_pool_inited) pool_init();
    if (g_free_top > 0) {
        msg = &g_pool[g_free_stack[--g_free_top]];
    }
    osal_mutex_unlock(&g_pool_lock);
    return msg;
}

void coms_pool_free(coms_mcu_msg_t* msg) {
    if (!msg) return;
    if (msg < &g_pool[0] || msg >= &g_pool[MW_MCU_COM_MSG_POOL_SIZE]) {
        mw_log_error("[coms] pool free bad ptr\n");
        return;
    }
    osal_mutex_lock(&g_pool_lock);
    if (g_free_top < MW_MCU_COM_MSG_POOL_SIZE) {
        g_free_stack[g_free_top++] = (uint16_t)(msg - g_pool);
    }
    osal_mutex_unlock(&g_pool_lock);
}

/* ---- 运行统计: 错误路径计数 + 限频日志, 经 coms_mcu_get_stats 观测 ---- */
static coms_mcu_stats_t g_stats;
static osal_mutex_t g_stats_lock = OSAL_MUTEX_INIT;
static uint32_t s_log_crc, s_log_pool, s_log_rx_drop, s_log_tx_drop,
                s_log_tx_short;
#define COMS_STAT_LOG_PERIOD_MS 5000u

/** 计数 +1; what 非空时限频打日志(同类首条立即, 其后每 5s 一条) */
static void stat_bump(uint32_t* cnt, uint32_t* last_log_ms, const char* what) {
    osal_mutex_lock(&g_stats_lock);
    uint32_t total = ++(*cnt);
    osal_mutex_unlock(&g_stats_lock);
    if (what) {
        uint32_t now = (uint32_t)osal_tick_ms();
        if (*last_log_ms == 0 ||
            now - *last_log_ms >= COMS_STAT_LOG_PERIOD_MS) {
            *last_log_ms = now;
            mw_log_warn("[coms] %s (total=%u)\n", what, (unsigned)total);
        }
    }
}

int coms_mcu_get_stats(coms_mcu_stats_t* out) {
    if (!out) return -1;
    osal_mutex_lock(&g_stats_lock);
    *out = g_stats;
    osal_mutex_unlock(&g_stats_lock);
    return 0;
}

/* ---- 帧编解码 ---- */
#if MW_MCU_COM_MSG_MIN_LEN != 14
#error "MCU protocol requires a 14-byte minimum frame"
#endif
#if MW_MCU_COM_MSG_MAX_LEN < 14 || MW_MCU_COM_MSG_MAX_LEN > 65545
#error "MCU frame capacity exceeds the 16-bit Len range"
#endif

static osal_mutex_t g_seq_lock = OSAL_MUTEX_INIT;
static osal_mutex_t g_send_lock = OSAL_MUTEX_INIT;
static uint16_t g_next_seq;
static osal_mutex_t g_time_lock = OSAL_MUTEX_INIT;
static coms_mcu_timestamp_provider_t g_timestamp_provider;

int coms_mcu_set_timestamp_provider(coms_mcu_timestamp_provider_t provider) {
    osal_mutex_lock(&g_time_lock);
    g_timestamp_provider = provider;
    osal_mutex_unlock(&g_time_lock);
    return 0;
}

static uint32_t frame_timestamp(void) {
    coms_mcu_timestamp_provider_t provider;
    osal_mutex_lock(&g_time_lock);
    provider = g_timestamp_provider;
    osal_mutex_unlock(&g_time_lock);
    return provider ? provider() : 0;
}

uint8_t coms_calc_crc(const uint8_t* buf) {
    uint8_t crc = 0;
    if (!buf) return 0;
    uint16_t len = coms_frame_body_len(buf);
    if (len < COMS_TIMESTAMP_LEN ||
        len > MW_MCU_COM_MSG_MAX_LEN - COMS_FRAME_OVERHEAD) return 0;
    for (int i = 1; i < COMS_HEADER_LEN + (int)len; i++) crc ^= buf[i];
    return crc;
}

int coms_frame_encode_ex(uint8_t* buf, uint16_t cmd, uint8_t flags,
                         uint16_t seq, uint32_t timestamp,
                         uint16_t datalen, const uint8_t* data) {
    if (!buf || datalen > COMS_MAX_PAYLOAD || (datalen && !data)) return -1;
    uint16_t len = (uint16_t)(COMS_TIMESTAMP_LEN + datalen);
    buf[0] = COMS_HEAD;
    buf[COMS_CMD_H_ADDR] = (uint8_t)(cmd >> 8);
    buf[COMS_CMD_L_ADDR] = (uint8_t)cmd;
    buf[COMS_FLAGS_ADDR] = flags & COMS_FLAG_MASK;
    buf[COMS_SEQ_H_ADDR] = (uint8_t)(seq >> 8);
    buf[COMS_SEQ_L_ADDR] = (uint8_t)seq;
    buf[COMS_LEN_H_ADDR] = (uint8_t)(len >> 8);
    buf[COMS_LEN_L_ADDR] = (uint8_t)len;
    buf[COMS_TIMESTAMP_ADDR]     = (uint8_t)(timestamp >> 24);
    buf[COMS_TIMESTAMP_ADDR + 1] = (uint8_t)(timestamp >> 16);
    buf[COMS_TIMESTAMP_ADDR + 2] = (uint8_t)(timestamp >> 8);
    buf[COMS_TIMESTAMP_ADDR + 3] = (uint8_t)timestamp;
    if (datalen) memcpy(buf + COMS_DATA_START, data, datalen);
    buf[COMS_DATA_START + datalen]     = coms_calc_crc(buf);
    buf[COMS_DATA_START + datalen + 1] = COMS_TAIL;
    return (int)datalen + MW_MCU_COM_MSG_MIN_LEN;
}

static int frame_encode_auto(uint8_t* buf, uint16_t cmd, uint8_t flags,
                              uint16_t datalen, const uint8_t* data) {
    if (!buf || datalen > COMS_MAX_PAYLOAD || (datalen && !data)) return -1;
    uint32_t timestamp = frame_timestamp();
    osal_mutex_lock(&g_seq_lock);
    uint16_t seq = g_next_seq++;
    osal_mutex_unlock(&g_seq_lock);
    return coms_frame_encode_ex(buf, cmd, flags, seq, timestamp, datalen, data);
}

int coms_frame_encode(uint8_t* buf, uint16_t cmd, uint16_t datalen,
                      const uint8_t* data) {
    return frame_encode_auto(buf, cmd, 0, datalen, data);
}

int coms_frame_check(const uint8_t* buf, int total_len) {
    if (!buf || total_len < MW_MCU_COM_MSG_MIN_LEN ||
        total_len > MW_MCU_COM_MSG_MAX_LEN) return -1;
    if (buf[0] != COMS_HEAD || buf[total_len - 1] != COMS_TAIL) return -1;
    uint16_t len = coms_frame_body_len(buf);
    if (len < COMS_TIMESTAMP_LEN ||
        (int)len + COMS_FRAME_OVERHEAD != total_len) return -1;
    if (coms_calc_crc(buf) != buf[total_len - 2]) return -1;
    return 0;
}

int coms_frame_escape(const uint8_t* raw, int len, uint8_t* wire, int cap) {
    if (!wire || cap < 2 || coms_frame_check(raw, len) != 0) return -1;
    int used = 0;
    wire[used++] = COMS_HEAD;
    for (int i = 1; i < len - 1; i++) {
        uint8_t b = raw[i];
        int count = (b == COMS_HEAD || b == COMS_ESCAPE) ? 2 : 1;
        if (used + count >= cap) return -1;
        if (count == 2) {
            wire[used++] = COMS_ESCAPE;
            wire[used++] = b == COMS_HEAD ? 0x01 : 0x02;
        } else {
            wire[used++] = b;
        }
    }
    wire[used++] = COMS_TAIL;
    return used;
}

int coms_frame_unescape(const uint8_t* wire, int len, uint8_t* raw, int cap) {
    if (!wire || !raw || len < MW_MCU_COM_MSG_MIN_LEN ||
        len > COMS_WIRE_MAX_LEN || cap < 2 ||
        wire[0] != COMS_HEAD || wire[len - 1] != COMS_TAIL) return -1;
    int used = 0;
    raw[used++] = COMS_HEAD;
    for (int i = 1; i < len - 1; i++) {
        uint8_t b = wire[i];
        if (b == COMS_HEAD) return -1;
        if (b == COMS_ESCAPE) {
            if (++i >= len - 1) return -1;
            if (wire[i] == 0x01) b = COMS_HEAD;
            else if (wire[i] == 0x02) b = COMS_ESCAPE;
            else return -1;
        }
        if (used >= cap - 1 || used >= MW_MCU_COM_MSG_MAX_LEN - 1) return -1;
        raw[used++] = b;
    }
    raw[used++] = COMS_TAIL;
    return coms_frame_check(raw, used) == 0 ? used : -1;
}

/* ==================== 传输 / 线程 ==================== */
static coms_transport_t* g_transport = NULL;
static osal_mq_t* g_rx_mq = NULL;
static osal_mq_t* g_tx_mq = NULL;
static volatile int g_running = 0;
/* 各线程活动节拍(selfcheck 判线程存活, 与链路健康解耦):
 * 每轮循环顶部刷新, 与是否收到数据无关 */
static volatile uint32_t g_tick_rx = 0;    /* rx_thread / spi_rx_thread */
static volatile uint32_t g_tick_parse = 0; /* parse_thread */
static volatile uint32_t g_tick_tx = 0;    /* tx_thread */
static osal_sem_t* g_done = NULL;


coms_transport_t* coms_transport_get(void) { return g_transport; }

static void transport_close(coms_transport_t* t) {
    if (!t) return;
    if (t->ops && t->ops->close) t->ops->close(t);
    free(t->impl);
    free(t);
}

static int transport_open(void) {
    if (g_transport) transport_close(g_transport);
#if MW_MCU_COM_TRANSPORT == 1
    /* SPI 主机 transact 模型: 排空线程经 transact 发请求帧+定长读帧,
     * 流式 write 仍用于主动下发命令帧 */
    coms_spi_cfg_t cfg = {MW_MCU_COM_SPI_DEV, MW_MCU_COM_SPI_MODE,
                          MW_MCU_COM_SPI_BITS, MW_MCU_COM_SPI_SPEED_HZ};
    g_transport = coms_spi_transport_create(&cfg);
#else
    coms_uart_cfg_t cfg = {MW_MCU_COM_UART_DEV, MW_MCU_COM_UART_BAUD,
                           MW_MCU_COM_UART_BITS, MW_MCU_COM_UART_PARITY,
                           MW_MCU_COM_UART_STOPS, MW_MCU_COM_UART_FLOWCTL};
    g_transport = coms_uart_transport_create(&cfg);
#endif
    if (!g_transport) return -1;
    return g_transport->ops->open(g_transport);
}

/* ---- 发送入口 ---- */
int coms_mcu_send(uint16_t cmd, uint8_t flags, const uint8_t* data,
                  uint16_t datalen) {
    if (!g_tx_mq || !g_running) return -1;
    if (datalen > COMS_MAX_PAYLOAD || (datalen && !data)) return -1;

    coms_mcu_msg_t* msg = coms_pool_alloc();
    if (!msg) {
        stat_bump(&g_stats.pool_empty, &s_log_pool,
                  "pool empty, tx frame dropped");
        return -1;
    }
    /* 流水号分配与入队必须同序，避免并发发送时后号先发。 */
    osal_mutex_lock(&g_send_lock);
    if (frame_encode_auto(msg->buffer, cmd, flags, datalen, data) < 0) {
        osal_mutex_unlock(&g_send_lock);
        coms_pool_free(msg);
        return -1;
    }

    coms_mcu_msg_t* p = msg;
    int rc = osal_mq_send(g_tx_mq, &p, 0);
    osal_mutex_unlock(&g_send_lock);
    if (rc != OSAL_OK) {
        coms_pool_free(msg);
        stat_bump(&g_stats.tx_drop, &s_log_tx_drop,
                  "tx queue full, frame dropped");
        return -1;
    }
    return 0;
}

int coms_send_frame(uint16_t cmd, uint16_t datalen, const uint8_t* data) {
    return coms_mcu_send(cmd, 0, data, datalen);
}

/* ---- MCU发起握手，SoC被动应答 ---- */
#if MW_MCU_COM_TRANSPORT == 0
static osal_mutex_t g_link_lock = OSAL_MUTEX_INIT;
static bool g_handshake;
static uint64_t g_last_online_ms;

static void coms_reset_link_state(void) {
    osal_mutex_lock(&g_link_lock);
    g_handshake = false;
    g_last_online_ms = 0;
    osal_mutex_unlock(&g_link_lock);
}

void coms_handshake_success(void) {
    osal_mutex_lock(&g_link_lock);
    g_handshake = true;
    g_last_online_ms = osal_tick_ms();
    osal_mutex_unlock(&g_link_lock);
    mw_log_info("[coms] handshake ok\n");
}

void coms_heartbeat_success(void) {
    osal_mutex_lock(&g_link_lock);
    if (g_handshake) g_last_online_ms = osal_tick_ms();
    osal_mutex_unlock(&g_link_lock);
}

bool coms_mcu_get_handshake_state(void) {
    osal_mutex_lock(&g_link_lock);
    bool handshake = g_handshake;
    osal_mutex_unlock(&g_link_lock);
    return handshake;
}

uint64_t coms_mcu_get_last_online_ms(void) {
    osal_mutex_lock(&g_link_lock);
    uint64_t last_online_ms = g_last_online_ms;
    osal_mutex_unlock(&g_link_lock);
    return last_online_ms;
}
#else
static volatile bool g_handshake = false;

void coms_handshake_success(void) {
    g_handshake = true;
    mw_log_info("[coms] handshake ok\n");
}

bool coms_mcu_get_handshake_state(void) { return g_handshake; }
#endif

/* ---- 线程 ---- */
static void rx_enqueue(const uint8_t* rx, int total) {
    coms_mcu_msg_t* msg = coms_pool_alloc();
    if (!msg) {
        stat_bump(&g_stats.pool_empty, &s_log_pool,
                  "pool empty, rx frame dropped");
        return;
    }
    memcpy(msg->buffer, rx, (size_t)total);
    if (osal_mq_send(g_rx_mq, &msg, 0) != OSAL_OK) {
        coms_pool_free(msg);
        stat_bump(&g_stats.rx_drop, &s_log_rx_drop,
                  "rx queue full, frame dropped");
    } else {
        stat_bump(&g_stats.frames_ok, NULL, NULL);
    }
}

typedef struct {
    uint8_t wire[COMS_WIRE_MAX_LEN];
    int used;
    bool overflow;
} coms_rx_state_t;

#if MW_MCU_COM_TRANSPORT == 0
/* 返回>0为已反转义且校验通过的帧，-1为坏帧，0为尚未完整。 */
static int rx_byte(coms_rx_state_t* state, uint8_t b, uint8_t* raw, int cap) {
    if (b == COMS_HEAD) {
        int total = 0;
        if (state->overflow) {
            total = -1;
        } else if (state->used > 1) {
            state->wire[state->used++] = b;
            total = coms_frame_unescape(state->wire, state->used, raw, cap);
        }
        /* 同一分隔符也可作为下一帧头；连续0x8E不产生空帧。 */
        state->wire[0] = b;
        state->used = 1;
        state->overflow = false;
        return total;
    }
    if (!state->used || state->overflow) return 0;
    if (state->used >= COMS_WIRE_MAX_LEN - 1) {
        state->overflow = true;
        return 0;
    }
    state->wire[state->used++] = b;
    return 0;
}

static void rx_process(coms_rx_state_t* state, const uint8_t* data, int len) {
    uint8_t raw[MW_MCU_COM_MSG_MAX_LEN];
    for (int i = 0; i < len; i++) {
        int total = rx_byte(state, data[i], raw, sizeof(raw));
        if (total > 0) {
            // hex_config_data_print("coms rx", ":0x: ", raw, (uint16_t)total);
            rx_enqueue(raw, total);
        } else if (total < 0) {
            stat_bump(&g_stats.crc_err, &s_log_crc, "frame decode/check fail");
        }
    }
}

static void* rx_thread(void* arg) {
    (void)arg;
    uint8_t chunk[256];
    coms_rx_state_t state = {0};
    mw_log_info("[coms] rx thread start\n");

    while (g_running) {
        g_tick_rx = osal_tick_ms();
        int got = coms_transport_read(g_transport, chunk, sizeof(chunk),
                                      COMS_RX_READ_TMO_MS);
        if (!g_running) break;
        if (got > 0) {
            // hex_config_data_print("[diag] rx-raw", ":0x: ", chunk, (uint16_t)got);
            rx_process(&state, chunk, got);
        }
    }
    if (g_done) osal_sem_post(g_done);
    mw_log_info("[coms] rx thread exit\n");
    return NULL;
}
#endif /* MW_MCU_COM_TRANSPORT == 0 */

static void* parse_thread(void* arg) {
    (void)arg;
    mw_log_info("[coms] parse thread start\n");
    while (g_running) {
        g_tick_parse = osal_tick_ms();
        coms_mcu_msg_t* msg = NULL;
        if (osal_mq_recv(g_rx_mq, &msg, COMS_MQ_POLL_MS) != OSAL_OK) continue;

        uint16_t cmd = ((uint16_t)msg->buffer[COMS_CMD_H_ADDR] << 8) |
                       msg->buffer[COMS_CMD_L_ADDR];
        uint16_t datalen = (uint16_t)(coms_frame_body_len(msg->buffer) -
                                      COMS_TIMESTAMP_LEN);
        coms_parse_dispatch(msg->buffer, cmd, datalen);
        coms_pool_free(msg);
    }
    if (g_done) osal_sem_post(g_done);
    mw_log_info("[coms] parse thread exit\n");
    return NULL;
}

static int transmit_frame(const uint8_t* raw, int total) {
    uint8_t wire[COMS_WIRE_MAX_LEN];
    int len = coms_frame_escape(raw, total, wire, sizeof(wire));
    if (len < 0) return -1;
/* UART 转义扩帧后的线速耗时可能超过原100ms预算。 */
#if MW_MCU_COM_TRANSPORT == 0
    uint32_t bits = 1 + MW_MCU_COM_UART_BITS + MW_MCU_COM_UART_STOPS +
                    (MW_MCU_COM_UART_PARITY != 0);
    uint32_t timeout_ms = 100 + (uint32_t)(((uint64_t)len * bits * 1000 +
                                 MW_MCU_COM_UART_BAUD - 1) / MW_MCU_COM_UART_BAUD);
#else
    uint32_t timeout_ms = 100;
#endif
    return coms_transport_write(g_transport, wire, len, timeout_ms) == len ? 0 : -1;
}

static void* tx_thread(void* arg) {
    (void)arg;
    mw_log_info("[coms] tx thread start\n");
    while (g_running) {
        g_tick_tx = osal_tick_ms();
        coms_mcu_msg_t* msg = NULL;
        if (osal_mq_recv(g_tx_mq, &msg, COMS_MQ_POLL_MS) != OSAL_OK) continue;

        int total = (int)coms_frame_body_len(msg->buffer) + COMS_FRAME_OVERHEAD;
        if (transmit_frame(msg->buffer, total) != 0) {
            stat_bump(&g_stats.tx_short, &s_log_tx_short, "tx write short");
        }
        coms_pool_free(msg);
    }
    if (g_done) osal_sem_post(g_done);
    mw_log_info("[coms] tx thread exit\n");
    return NULL;
}

#if MW_MCU_COM_TRANSPORT == 1 /* SPI 主机排空(门铃驱动, 替代 UART 读流 rx 线程) */

/** 定长读帧头8B，再按Len读取Timestamp/Payload/CheckSum/帧尾。 */
static int spi_read_frame(uint8_t* rx, int cap) {
    uint8_t hdr[COMS_HEADER_LEN];
    if (coms_transport_transact(g_transport, NULL, 0, hdr, sizeof(hdr),
                                COMS_RX_READ_TMO_MS) != (int)sizeof(hdr))
        return -1;
    if (hdr[0] != COMS_HEAD) return -1;
    uint16_t len = coms_frame_body_len(hdr);
    int total = (int)len + COMS_FRAME_OVERHEAD;
    if (len < COMS_TIMESTAMP_LEN || total > cap) return -1;
    memcpy(rx, hdr, sizeof(hdr));
    int remain = total - (int)sizeof(hdr);
    if (coms_transport_transact(g_transport, NULL, 0, rx + sizeof(hdr),
                                remain, COMS_RX_READ_TMO_MS) != remain)
        return -1;
    return total;
}

/** 本轮最多读 MAX_FRAMES 帧；读失败或无帧即结束。 */
static void spi_drain(void) {
    uint8_t rx[MW_MCU_COM_MSG_MAX_LEN];
    uint8_t req[MW_MCU_COM_MSG_MIN_LEN];

    coms_frame_encode(req, MW_MCU_COM_SPI_GEN_REQ_CMD, 0, NULL);
    if (coms_transport_transact(g_transport, req, sizeof(req), NULL, 0,
                                COMS_RX_READ_TMO_MS) < 0)
        return; /* spidev 未就绪等: 静默, 下一轮重试 */

    for (int i = 0; i < MW_MCU_COM_SPI_MAX_FRAMES; i++) {
        int total = spi_read_frame(rx, (int)sizeof(rx));
        if (total < 0) break;
        if (coms_frame_check(rx, total) != 0) {
            stat_bump(&g_stats.crc_err, &s_log_crc, "frame check fail");
            break;
        }

        rx_enqueue(rx, total);
        /* SPI 无自主心跳: 首个有效帧即确认链路正常 */
        if (!g_handshake) coms_handshake_success();
    }
}
static void* spi_rx_thread(void* arg) {
    (void)arg;
    gpio_t ready = GPIO_INVALID;
    mw_log_info("[coms] spi drain thread start\n");

    if (MW_MCU_COM_SPI_READY_GPIO[0]) {
        ready = gpio_get(MW_MCU_COM_SPI_READY_GPIO);
        if (ready == GPIO_INVALID) {
            mw_log_warn("[coms] ready gpio %s invalid, fallback poll\n",
                        MW_MCU_COM_SPI_READY_GPIO);
        } else {
            gpio_set_dir(ready, GPIO_DIR_INPUT);
        }
    }

    while (g_running) {
        g_tick_rx = osal_tick_ms();
        if (ready != GPIO_INVALID) {
            if (gpio_read(ready) == 0) spi_drain(); /* 门铃低有效 */
            osal_delay_ms(10); /* 门铃电平轮询步进(hal_gpio IRQ 扩展后可改投递) */
        } else {
            spi_drain();
            osal_delay_ms(MW_MCU_COM_SPI_POLL_MS);
        }
    }
    if (g_done) osal_sem_post(g_done);
    mw_log_info("[coms] spi drain thread exit\n");
    return NULL;
}
#endif /* MW_MCU_COM_TRANSPORT == 1 */

/* ---- 自检 ---- */
static int coms_selfcheck(void) {
    if (!g_running) return -1;
    /* 判各线程存活(每轮循环 <=100ms 刷新一次), 与链路健康解耦:
     * 链路状态走 coms_mcu_get_handshake_state()/事件回调观测 */
    uint32_t now = (uint32_t)osal_tick_ms();
    return (now - g_tick_rx < COMS_SELFCHECK_IDLE_MS &&
            now - g_tick_parse < COMS_SELFCHECK_IDLE_MS &&
            now - g_tick_tx < COMS_SELFCHECK_IDLE_MS) ? 0 : -1;
}

/* 队列残留消息归还池槽: 防止反复 init/deinit 后池槽逐步流失 */
static void mq_drain_to_pool(osal_mq_t* mq) {
    coms_mcu_msg_t* msg;
    while (osal_mq_recv(mq, &msg, 0) == OSAL_OK && msg) coms_pool_free(msg);
}

/* ---- 生命周期 ---- */
int coms_mcu_is_started(void) { return g_running; }

int coms_mcu_init(void) {
    if (g_running) return 0;

#ifdef OSAL_OS_LINUX
    /* GPIO54 使用 Linux 全局编号，不依赖板级逻辑名映射。 */
    FILE* gpio_export = fopen("/sys/class/gpio/export", "w");
    if (!gpio_export) {
        mw_log_error("[coms] gpio54 export open fail\n");
        return -1;
    }
    int export_ret = fprintf(gpio_export, "%d", 54);
    int export_errno = export_ret < 0 ? errno : 0;
    if (fclose(gpio_export) != 0 && !export_errno) export_errno = errno;
    if (export_errno && export_errno != EBUSY) {
        mw_log_error("[coms] gpio54 export fail: %d\n", export_errno);
        return -1;
    }
    if (gpio_set_dir(54, GPIO_DIR_OUTPUT) != 0 || gpio_write(54, 1) != 0) {
        mw_log_error("[coms] gpio54 set high fail\n");
        return -1;
    }
    mw_log_info("[coms] gpio54 set high success.\n");
#endif

    /* 重置消息池: 上次异常关停可能有槽位未归还, 此处统一吸收 */
    osal_mutex_lock(&g_pool_lock);
    pool_init();
    osal_mutex_unlock(&g_pool_lock);

    g_rx_mq = osal_mq_create(sizeof(coms_mcu_msg_t*), MW_MCU_COM_RX_QUEUE_LEN);
    g_tx_mq = osal_mq_create(sizeof(coms_mcu_msg_t*), MW_MCU_COM_QUEUE_LEN);
    if (!g_rx_mq || !g_tx_mq) {
        mw_log_error("[coms] mq create fail\n");
        goto fail;
    }

    g_done = osal_sem_create(0, 4); /* 计数=3线程各 post 一次, max=4 留余 */
    if (!g_done) goto fail;

    if (transport_open() != 0) {
        mw_log_warn("[coms] transport open fail, frame path still active\n");
    }

#if MW_MCU_COM_TRANSPORT == 0
    coms_reset_link_state();
#else
    g_handshake = false;
#endif
    g_tick_rx = g_tick_parse = g_tick_tx = osal_tick_ms();
    g_running = 1;

#if MW_MCU_COM_TRANSPORT == 1
    if (mw_pthread_create("coms_spi", NULL, spi_rx_thread) != 0) goto fail_thd;
#else
    if (mw_pthread_create("coms_rx", NULL, rx_thread) != 0) goto fail_thd;
#endif
    if (mw_pthread_create("coms_parse", NULL, parse_thread) != 0) goto fail_thd;
    if (mw_pthread_create("coms_tx", NULL, tx_thread) != 0) goto fail_thd;

    mw_module_register_check(MW_MOD_COMS_MCU, coms_selfcheck);
    mw_log_info("[coms] init ok, transport=%s\n",
                g_transport ? g_transport->name : "(none)");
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

int coms_mcu_deinit(void) {
    if (!g_running) return 0;
    g_running = 0;
#if MW_MCU_COM_TRANSPORT != 0
    g_handshake = false;
#endif
    /* 等三线程(rx/parse/tx)退出各 post 一次 done; 不再靠固定 delay 兜底。
     * 三线程最迟 COMS_RX_READ_TMO_MS/COMS_MQ_POLL_MS(~100ms) 内观测到
     * g_running=0 并退出, 每次 wait 500ms 足够。 */
    if (g_done) {
        for (int i = 0; i < 3; i++) osal_sem_timedwait(g_done, 500);
    }
    if (g_done) { osal_sem_delete(g_done); g_done = NULL; }
#if MW_MCU_COM_TRANSPORT == 0
    coms_reset_link_state();
#endif
    /* 队列残留消息归还池槽(等待已覆盖线程退出; 极端卡死场景由
     * 下次 init 的池重置兜底) */
    if (g_rx_mq) { mq_drain_to_pool(g_rx_mq); osal_mq_delete(g_rx_mq); g_rx_mq = NULL; }
    if (g_tx_mq) { mq_drain_to_pool(g_tx_mq); osal_mq_delete(g_tx_mq); g_tx_mq = NULL; }
    transport_close(g_transport);
    g_transport = NULL;
    return 0;
}

#endif /* MW_MCU_COM_ENABLE */