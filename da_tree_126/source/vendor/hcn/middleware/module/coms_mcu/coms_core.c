/**
 * @brief coms_core.c -- MCU 通信框架核心
 *
 * 负责：静态消息池、帧编解码、RX/解析/TX 三线、运行时传输选择
 * (UART/SPI)、心跳握手重试、生命周期与自检。协议命令的 payload
 * 语义由 coms_parse.c（解析分发）与 coms_send.c（下发组帧）承载；
 * 本文件只做"无传输语义"的搬运与编排。
 *
 * 线程模型（OSAL，仿 msg_manage worker 范式），按 MW_MCU_COM_TRANSPORT
 * 编译期选定拉起：
 *   UART  rx_thread  读流组帧(头/长/CRC/尾) -> 池分配 -> rx_mq
 *   SPI   spi_rx_thread  门铃GPIO(低有效)或定时 -> 发通用请求帧(0x4000)
 *         -> transact 定长读帧头/帧体 -> 池分配 -> rx_mq
 *         (从机单次最多 MW_MCU_COM_SPI_MAX_FRAMES 帧, 帧头 bit7=还有数据;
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

#if MW_MCU_COM_ENABLE

#define COMS_SELFCHECK_IDLE_MS 1000u   /* 线程心跳判活阈值 */
#define COMS_RX_READ_TMO_MS    100u    /* rx 组帧单次读超时(同时驱动心跳) */
#define COMS_MQ_POLL_MS        100u    /* parse/tx 队列轮询超时(可退出) */
#define COMS_HB_PERIOD         MW_MCU_COM_HB_PERIOD_MS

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
uint8_t coms_calc_crc(const uint8_t* buf) {
    uint8_t crc = 0;
    if (!buf) return 0;
    uint16_t datalen = ((uint16_t)buf[COMS_LEN_L_ADDR] << 8) |
                       buf[COMS_LEN_H_ADDR];
    /* 边界保护：CRC 覆盖 [0, datalen+MIN_LEN-3]，须落在帧缓冲内。
     * 独立导出函数无调用方上下文，裸用被篡改的 datalen 会越界读。 */
    if (datalen > MW_MCU_COM_MSG_MAX_LEN - MW_MCU_COM_MSG_MIN_LEN) return 0;
    for (int i = 0; i <= (int)datalen + MW_MCU_COM_MSG_MIN_LEN - 3; i++) {
        crc ^= buf[i];
    }
    return crc;
}

int coms_frame_encode(uint8_t* buf, uint16_t cmd, uint16_t datalen,
                      const uint8_t* data) {
    if (!buf || datalen > MW_MCU_COM_MSG_MAX_LEN - MW_MCU_COM_MSG_MIN_LEN) return -1;
    buf[0] = COMS_HEAD_1;
    buf[1] = COMS_HEAD_2;
    buf[2] = 0x00;
    buf[3] = 0x01;
    buf[COMS_CMD_L_ADDR] = (uint8_t)(cmd >> 8);
    buf[COMS_CMD_H_ADDR] = (uint8_t)(cmd & 0xff);
    buf[COMS_LEN_L_ADDR] = (uint8_t)(datalen >> 8);
    buf[COMS_LEN_H_ADDR] = (uint8_t)(datalen & 0xff);
    if (datalen > 0 && data) memcpy(buf + COMS_DATA_START, data, datalen);
    buf[COMS_DATA_START + datalen]     = coms_calc_crc(buf);
    buf[COMS_DATA_START + datalen + 1] = COMS_TAIL;
    return (int)datalen + MW_MCU_COM_MSG_MIN_LEN;
}

int coms_frame_check(const uint8_t* buf, int total_len) {
    if (!buf || total_len < MW_MCU_COM_MSG_MIN_LEN) return -1;
    /* SPI 多帧标志: 第 2 帧头可为 0x24(最后一包) 或 0xA4(bit7=还有数据);
     * UART 恒为 0x24, 宽松接受由 CRC 校验兜底防误同步 */
    if (buf[0] != COMS_HEAD_1 ||
        (buf[1] != COMS_HEAD_2 && buf[1] != COMS_HEAD_2_MORE))
        return -1;
    uint16_t datalen = ((uint16_t)buf[COMS_LEN_L_ADDR] << 8) |
                       buf[COMS_LEN_H_ADDR];
    if ((int)datalen + MW_MCU_COM_MSG_MIN_LEN != total_len) return -1;
    if (buf[total_len - 1] != COMS_TAIL) return -1;
    if (coms_calc_crc(buf) != buf[total_len - 2]) return -1;
    return 0;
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
int coms_send_frame(uint16_t cmd, uint16_t datalen, const uint8_t* data) {
    if (!g_tx_mq || !g_running) return -1;
    if (datalen > MW_MCU_COM_MSG_MAX_LEN - MW_MCU_COM_MSG_MIN_LEN) return -1;

    coms_mcu_msg_t* msg = coms_pool_alloc();
    if (!msg) {
        stat_bump(&g_stats.pool_empty, &s_log_pool,
                  "pool empty, tx frame dropped");
        return -1;
    }
    if (coms_frame_encode(msg->buffer, cmd, datalen, data) < 0) {
        coms_pool_free(msg);
        return -1;
    }

    coms_mcu_msg_t* p = msg;
    if (osal_mq_send(g_tx_mq, &p, 0) != OSAL_OK) {
        coms_pool_free(msg);
        stat_bump(&g_stats.tx_drop, &s_log_tx_drop,
                  "tx queue full, frame dropped");
        return -1;
    }
    return 0;
}

/* ---- 心跳 / 握手 ---- */
static osal_timer_t* g_hb_timer = NULL;
static volatile bool g_handshake = false;
static volatile uint16_t g_hb_retry = 0;

void coms_handshake_success(void) {
    g_handshake = true;
    if (g_hb_timer) osal_timer_stop(g_hb_timer);
    mw_log_info("[coms] handshake ok\n");
}

bool coms_mcu_get_handshake_state(void) { return g_handshake; }

#if MW_MCU_COM_TRANSPORT == 0 /* 心跳仅 UART; SPI 首帧判活 */
static void hb_timer_cb(void* param) {
    (void)param;
    if (g_handshake) return;
    if (g_hb_retry < MW_MCU_COM_HB_MAX_RETRY) {
        g_hb_retry++;
        coms_send_heartbeat();
    } else {
        if (g_hb_timer) osal_timer_stop(g_hb_timer);
        mw_log_warn("[coms] handshake timeout after %u retries\n",
                    (unsigned)g_hb_retry);
    }
}
#endif

/* ---- 线程 ---- */
#if MW_MCU_COM_TRANSPORT == 0 /* UART: 读流组帧(SPI 路径见下方排空线程) */
/** 尽力读 up to want 字节；返回已读(0..want)；-1=关停。
 * 任一 transport 读一轮无新数据即让出(不死等填满)——否则半窗会一直敞着、
 * 把后续帧的字节并进同一缓冲，导致错位并拖住后续帧的接收。 */
static int rx_read_up_to(uint8_t* dst, int want) {
    int got = 0;
    while (got < want) {
        int r = coms_transport_read(g_transport, dst + got, want - got,
                                    COMS_RX_READ_TMO_MS);
        if (r > 0) got += r;
        if (!g_running) return -1;
        if (r <= 0) break; /* 一轮无进度即让出，返回已收 got 字节 */
    }
    return got;
}

/* 读 1 字节：1=已读到, 0=超时无数据, -1=关停/错误。 */
static int rx_read_one(uint8_t* dst) {
    int r = coms_transport_read(g_transport, dst, 1, COMS_RX_READ_TMO_MS);
    if (r > 0) return 1;
    if (!g_running) return -1;
    return 0;
}

/* 头同步滑窗：在已收 wlen 字节上逐字节滑动，直到窗头 [0][1]=$$。
 * 返回同步后窗长(>=2)；<0 关停；==0 补读超时无法成头(丢弃这段)。 */
static int rx_sync_head(uint8_t* rx, int wlen) {
    while (g_running &&
           (wlen < 2 || rx[0] != COMS_HEAD_1 || rx[1] != COMS_HEAD_2)) {
        if (wlen > 1) { memmove(rx, rx + 1, (size_t)(wlen - 1)); wlen--; }
        int r = rx_read_one(rx + wlen);
        if (r < 0) return -1;
        if (r == 0) return 0; /* 补读超时，窗仍不足一帧头 */
        wlen++;
    }
    return g_running ? wlen : -1;
}

static void* rx_thread(void* arg) {
    (void)arg;
    uint8_t rx[MW_MCU_COM_MSG_MAX_LEN];
    mw_log_info("[coms] rx thread start\n");
    mw_delay_ms(5000);
    mw_log_info("[coms] start send version request!\n");
    coms_send_req_version();

    while (g_running) {
        g_tick_rx = osal_tick_ms();

        /* 1) 取窗：最多头部 10 字节；不足也给滑窗种子(不作死等) */
        int got = rx_read_up_to(rx, MW_MCU_COM_MSG_MIN_LEN);
        if (got < 0) break;
        if (got == 0) continue; /* 空窗：继续收 */
        /* 【诊断探针】只要真收到字节就原样打印(不经过 CRC 门)，
         * 用于区分 链路(无字节) vs 波特率/组帧(有字节但乱码)。 */
        hex_config_data_print("[diag] rx-raw", ":0x: ", rx, (uint16_t)got);

        /* 2) 头同步：滑窗延伸至 [0][1]=$$；噪声逐字节滚出，不吞后续帧 */
        int wlen = rx_sync_head(rx, got);
        if (wlen < 0) break;
        if (wlen == 0) continue; /* 不足一帧头，丢弃这段重同步 */

        /* 3) 补满帧头 10 字节后才可信任长度字段 [6][7] */
        while (wlen < MW_MCU_COM_MSG_MIN_LEN) {
            int r = rx_read_one(rx + wlen);
            if (r < 0) { wlen = -1; break; }
            if (r == 0) { wlen = 0; break; } /* 头部不完整，重同步 */
            wlen++;
        }
        if (wlen < 2) continue;

        uint16_t datalen = ((uint16_t)rx[COMS_LEN_L_ADDR] << 8) |
                           rx[COMS_LEN_H_ADDR];
        int total = (int)datalen + MW_MCU_COM_MSG_MIN_LEN;
        if (datalen == 0 || total > MW_MCU_COM_MSG_MAX_LEN) continue;

        /* 4) 读帧体：不足即残帧，丢弃重同步(不再死等) */
        int body = rx_read_up_to(rx + wlen, total - wlen);
        if (body < 0) break;
        if (wlen + body < total) {
            mw_log_warn("[coms] half frame %d/%d, drop\n",
                        wlen + body, total);
            continue; /* 半帧超时: 尾字节未按时到达(被抢/链路丢字节) */
        }

        /* 5) 校验：仅在整帧有效后才打印——噪帧不再刷屏 */
        if (coms_frame_check(rx, total) != 0) {
            stat_bump(&g_stats.crc_err, &s_log_crc, "frame check fail");
            continue;
        }
        hex_config_data_print("coms rx", ":0x: ", rx, (uint16_t)total);

        coms_mcu_msg_t* msg = coms_pool_alloc();
        if (msg) {
            memcpy(msg->buffer, rx, (size_t)total);
            coms_mcu_msg_t* p = msg;
            if (osal_mq_send(g_rx_mq, &p, 0) != OSAL_OK) {
                coms_pool_free(msg);
                stat_bump(&g_stats.rx_drop, &s_log_rx_drop,
                          "rx queue full, frame dropped");
            } else {
                stat_bump(&g_stats.frames_ok, NULL, NULL);
            }
        } else {
            stat_bump(&g_stats.pool_empty, &s_log_pool,
                      "pool empty, rx frame dropped");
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

        uint16_t cmd = ((uint16_t)msg->buffer[COMS_CMD_L_ADDR] << 8) |
                       msg->buffer[COMS_CMD_H_ADDR];
        uint16_t datalen = ((uint16_t)msg->buffer[COMS_LEN_L_ADDR] << 8) |
                           msg->buffer[COMS_LEN_H_ADDR];
        coms_parse_dispatch(msg->buffer, cmd, datalen);
        coms_pool_free(msg);
    }
    if (g_done) osal_sem_post(g_done);
    mw_log_info("[coms] parse thread exit\n");
    return NULL;
}

static void* tx_thread(void* arg) {
    (void)arg;
    mw_log_info("[coms] tx thread start\n");
    while (g_running) {
        g_tick_tx = osal_tick_ms();
        coms_mcu_msg_t* msg = NULL;
        if (osal_mq_recv(g_tx_mq, &msg, COMS_MQ_POLL_MS) != OSAL_OK) continue;

        uint16_t datalen = ((uint16_t)msg->buffer[COMS_LEN_L_ADDR] << 8) |
                           msg->buffer[COMS_LEN_H_ADDR];
        int total = (int)datalen + MW_MCU_COM_MSG_MIN_LEN;
        if (coms_transport_write(g_transport, msg->buffer, total, 100) < total) {
            stat_bump(&g_stats.tx_short, &s_log_tx_short, "tx write short");
        }
        coms_pool_free(msg);
    }
    if (g_done) osal_sem_post(g_done);
    mw_log_info("[coms] tx thread exit\n");
    return NULL;
}

#if MW_MCU_COM_TRANSPORT == 1 /* SPI 主机排空(门铃驱动, 替代 UART 读流 rx 线程) */

/** 定长读一个从机整帧: 先读 10B 帧头, 按长度读帧体。返回总长, <0 失败 */
static int spi_read_frame(uint8_t* rx, int cap) {
    uint8_t hdr[MW_MCU_COM_MSG_MIN_LEN];
    if (coms_transport_transact(g_transport, NULL, 0, hdr,
                                MW_MCU_COM_MSG_MIN_LEN,
                                COMS_RX_READ_TMO_MS) != MW_MCU_COM_MSG_MIN_LEN)
        return -1;
    if (hdr[0] != COMS_HEAD_1 ||
        (hdr[1] != COMS_HEAD_2 && hdr[1] != COMS_HEAD_2_MORE))
        return -1;
    uint16_t datalen = ((uint16_t)hdr[COMS_LEN_L_ADDR] << 8) |
                       hdr[COMS_LEN_H_ADDR];
    int total = (int)datalen + MW_MCU_COM_MSG_MIN_LEN;
    if (total > cap) return -1;
    memcpy(rx, hdr, MW_MCU_COM_MSG_MIN_LEN);
    if (total > MW_MCU_COM_MSG_MIN_LEN &&
        coms_transport_transact(g_transport, NULL, 0,
                                rx + MW_MCU_COM_MSG_MIN_LEN,
                                total - MW_MCU_COM_MSG_MIN_LEN,
                                COMS_RX_READ_TMO_MS) !=
            total - MW_MCU_COM_MSG_MIN_LEN)
        return -1;
    return total;
}

/** 一轮排空: 发通用请求帧 -> 收最多 MAX_FRAMES 帧(帧头 bit7=还有数据续收) */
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

        coms_mcu_msg_t* msg = coms_pool_alloc();
        if (msg) {
            memcpy(msg->buffer, rx, (size_t)total);
            coms_mcu_msg_t* p = msg;
            if (osal_mq_send(g_rx_mq, &p, 0) != OSAL_OK) {
                coms_pool_free(msg);
                stat_bump(&g_stats.rx_drop, &s_log_rx_drop,
                          "rx queue full, frame dropped");
            } else {
                stat_bump(&g_stats.frames_ok, NULL, NULL);
            }
        } else {
            stat_bump(&g_stats.pool_empty, &s_log_pool,
                      "pool empty, rx frame dropped");
        }
        if (!(rx[1] & 0x80)) break; /* bit7=0: 最后一包 */
    }
    /* SPI 无自主心跳: 首个有效帧即确认链路正常 */
    if (!g_handshake) coms_handshake_success();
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

    g_handshake = false;
    g_hb_retry = 0;
    g_tick_rx = g_tick_parse = g_tick_tx = osal_tick_ms();
    g_running = 1;

#if MW_MCU_COM_TRANSPORT == 1
    if (mw_pthread_create("coms_spi", NULL, spi_rx_thread) != 0) goto fail_thd;
#else
    if (mw_pthread_create("coms_rx", NULL, rx_thread) != 0) goto fail_thd;
#endif
    if (mw_pthread_create("coms_parse", NULL, parse_thread) != 0) goto fail_thd;
    if (mw_pthread_create("coms_tx", NULL, tx_thread) != 0) goto fail_thd;

#if MW_MCU_COM_TRANSPORT == 0
    /* UART: 周期握手心跳; SPI 无自主心跳(排空线程首帧判活) */
    g_hb_timer = osal_timer_create(hb_timer_cb, NULL, true);
    if (g_hb_timer) osal_timer_start(g_hb_timer, COMS_HB_PERIOD);
#endif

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
    if (g_hb_timer) { osal_timer_delete(g_hb_timer); g_hb_timer = NULL; }
    /* 等三线程(rx/parse/tx)退出各 post 一次 done; 不再靠固定 delay 兜底。
     * 三线程最迟 COMS_RX_READ_TMO_MS/COMS_MQ_POLL_MS(~100ms) 内观测到
     * g_running=0 并退出, 每次 wait 500ms 足够。 */
    if (g_done) {
        for (int i = 0; i < 3; i++) osal_sem_timedwait(g_done, 500);
    }
    if (g_done) { osal_sem_delete(g_done); g_done = NULL; }
    /* 队列残留消息归还池槽(等待已覆盖线程退出; 极端卡死场景由
     * 下次 init 的池重置兜底) */
    if (g_rx_mq) { mq_drain_to_pool(g_rx_mq); osal_mq_delete(g_rx_mq); g_rx_mq = NULL; }
    if (g_tx_mq) { mq_drain_to_pool(g_tx_mq); osal_mq_delete(g_tx_mq); g_tx_mq = NULL; }
    transport_close(g_transport);
    g_transport = NULL;
    return 0;
}

#endif /* MW_MCU_COM_ENABLE */