/**
 * @brief coms_spi.c -- SPI 传输实现(包装 hal_spi)，主机 transact 模型
 *
 * 板=主机 / MCU(GD32L235RBT6)=从机, MODE0。SPI 主机为"交换"语义：
 * 主机不发时钟则无数据可读, 故除流式 write/read 外提供 transact——
 * 一次 CS 事务内的定长全双工交换(发通用请求帧 / 定长读帧头帧体),
 * 由 coms_core 的 SPI 排空线程调用。多线程并发访问同一 fd 会交错
 * CS/时钟序列, 这里以互斥锁串行化。
 */
#include "coms_transport.h"
#include "hal_spi.h"
#include "osal.h"
#include "mw_lock.h"
#include <stdlib.h>
#include <string.h>

/* 传输实现不随 MW_MCU_COM_ENABLE 裁剪：只依赖常编的 hal_spi，
 * 禁用时对应工厂未被 coms_core 引用，.a 中不会被链入。 */

struct coms_spi_priv {
    hal_spi_t* hal;
    coms_spi_cfg_t cfg;
};

/* 总线串行化(排空线程读 / tx 线程写并发) */
static osal_mutex_t s_bus_lock = OSAL_MUTEX_INIT;

static int spi_t_open(coms_transport_t* t) {
    struct coms_spi_priv* p = (struct coms_spi_priv*)t->impl;
    if (!p) return -1;
    if (p->hal) return 0; /* 已打开 */
    p->hal = hal_spi_open(p->cfg.dev);
    if (!p->hal) return -1;
    /* fd 懒打开: spidev 节点未就绪时 setup 仅记录参数, 首次 transfer 自愈重试 */
    if (hal_spi_setup(p->hal, p->cfg.mode, p->cfg.bits, p->cfg.speed_hz) != 0) {
        hal_spi_close(p->hal);
        p->hal = NULL;
        return -1;
    }
    return 0;
}

static void spi_t_close(coms_transport_t* t) {
    struct coms_spi_priv* p = (struct coms_spi_priv*)t->impl;
    if (p && p->hal) {
        hal_spi_close(p->hal);
        p->hal = NULL;
    }
}

static int spi_t_write(coms_transport_t* t, const uint8_t* b, int len,
                       uint32_t timeout_ms) {
    struct coms_spi_priv* p = (struct coms_spi_priv*)t->impl;
    if (!p || !p->hal) return -1;
    MW_MUTEX_GUARD(&s_bus_lock);
    /* SPI 全双工：写侧 rx 丢弃 */
    return hal_spi_write(p->hal, b, len, timeout_ms) == 0 ? len : -1;
}

static int spi_t_read(coms_transport_t* t, uint8_t* b, int len,
                      uint32_t timeout_ms) {
    struct coms_spi_priv* p = (struct coms_spi_priv*)t->impl;
    if (!p || !p->hal) return -1;
    MW_MUTEX_GUARD(&s_bus_lock);
    /* SPI 全双工：读侧重发送 0 移位 */
    return hal_spi_read(p->hal, b, len, timeout_ms);
}

static void spi_t_flush(coms_transport_t* t) {
    struct coms_spi_priv* p = (struct coms_spi_priv*)t->impl;
    if (p && p->hal) hal_spi_flush(p->hal);
}

static int spi_t_transact(coms_transport_t* t, const uint8_t* tx, int tx_len,
                          uint8_t* rx, int rx_len, uint32_t timeout_ms) {
    struct coms_spi_priv* p = (struct coms_spi_priv*)t->impl;
    if (!p || !p->hal || (tx_len <= 0 && rx_len <= 0)) return -1;
    MW_MUTEX_GUARD(&s_bus_lock);

    if (tx && rx_len <= 0) { /* 纯写: 发请求帧 */
        return hal_spi_write(p->hal, tx, tx_len, timeout_ms) == 0 ? tx_len : -1;
    }
    if (!tx && rx_len > 0) { /* 纯读: 收帧头/帧体 */
        return hal_spi_read(p->hal, rx, rx_len, timeout_ms);
    }
    if (tx && rx_len > 0) { /* 全双工交换: 时钟出 max(tx,rx), tx 补 0xFF */
        int n = tx_len + rx_len; /* cmd bytes then rx_len response, full-duplex */
        if (n > HAL_SPI_MSG_MAX) return -1;
        uint8_t* txb = (uint8_t*)malloc((size_t)n);
        uint8_t* rxb = (uint8_t*)malloc((size_t)n);
        if (!txb || !rxb) {
            free(txb);
            free(rxb);
            return -1;
        }
        memset(txb, 0xFF, (size_t)n);
        if (tx_len > 0) memcpy(txb, tx, (size_t)tx_len);
        int r = hal_spi_transfer(p->hal, txb, rxb, n, timeout_ms);
        if (r == n && rx) {
            /* 请求期移位数据在前 tx_len 字节, 保留其后 */
            memcpy(rx, rxb + tx_len, (size_t)rx_len);
            r = rx_len;
        }
        free(txb);
        free(rxb);
        return r;
    }
    return -1;
}

static const coms_transport_ops_t s_spi_ops = {
    .open = spi_t_open, .close = spi_t_close, .write = spi_t_write,
    .read = spi_t_read, .flush = spi_t_flush, .transact = spi_t_transact,
};

coms_transport_t* coms_spi_transport_create(const coms_spi_cfg_t* cfg) {
    if (!cfg || !cfg->dev || !cfg->dev[0]) return NULL;
    coms_transport_t* t = (coms_transport_t*)calloc(1, sizeof(*t));
    struct coms_spi_priv* p = (struct coms_spi_priv*)calloc(1, sizeof(*p));
    if (!t || !p) {
        free(t);
        free(p);
        return NULL;
    }
    p->cfg = *cfg;
    t->ops = &s_spi_ops;
    t->name = cfg->dev;
    t->impl = p;
    return t;
}
