/**
 * @brief coms_uart.c -- UART 传输实现(包装 hal_uart)
 * 打开/配置/收发全部委托 hal_uart；符合 coms_transport 中立接口，
 * 使 coms_core 对底层 UART/SPI 无感知（运行时双兼容的一侧）。
 */
#include "coms_transport.h"
#include "hal_uart.h"
#include <stdlib.h>
#include <string.h>

/* 传输实现不随 MW_MCU_COM_ENABLE 裁剪：只依赖常编的 hal_uart，
 * 禁用时对应工厂未被 coms_core 引用，.a 中不会被链入。 */

struct coms_uart_priv {
    hal_uart_t* hal;
    coms_uart_cfg_t cfg;
};

static int uart_t_open(coms_transport_t* t) {
    struct coms_uart_priv* p = (struct coms_uart_priv*)t->impl;
    if (!p) return -1;
    if (p->hal) return 0; /* 已打开 */
    p->hal = hal_uart_open(p->cfg.dev);
    if (!p->hal) return -1;
    if (hal_uart_setup(p->hal, p->cfg.baud, p->cfg.bits, p->cfg.parity,
                       p->cfg.stops, p->cfg.flowctl) != 0) {
        hal_uart_close(p->hal);
        p->hal = NULL;
        return -1;
    }
    return 0;
}

static void uart_t_close(coms_transport_t* t) {
    struct coms_uart_priv* p = (struct coms_uart_priv*)t->impl;
    if (p && p->hal) {
        hal_uart_close(p->hal);
        p->hal = NULL;
    }
}

static int uart_t_write(coms_transport_t* t, const uint8_t* b, int len,
                        uint32_t timeout_ms) {
    struct coms_uart_priv* p = (struct coms_uart_priv*)t->impl;
    return (p && p->hal) ? hal_uart_write(p->hal, b, len, timeout_ms) : -1;
}

static int uart_t_read(coms_transport_t* t, uint8_t* b, int len,
                       uint32_t timeout_ms) {
    struct coms_uart_priv* p = (struct coms_uart_priv*)t->impl;
    return (p && p->hal) ? hal_uart_read(p->hal, b, len, timeout_ms) : -1;
}

static void uart_t_flush(coms_transport_t* t) {
    struct coms_uart_priv* p = (struct coms_uart_priv*)t->impl;
    if (p && p->hal) hal_uart_flush(p->hal);
}

static const coms_transport_ops_t s_uart_ops = {
    .open = uart_t_open, .close = uart_t_close, .write = uart_t_write,
    .read = uart_t_read, .flush = uart_t_flush,
};

coms_transport_t* coms_uart_transport_create(const coms_uart_cfg_t* cfg) {
    if (!cfg || !cfg->dev || !cfg->dev[0]) return NULL;
    coms_transport_t* t = (coms_transport_t*)calloc(1, sizeof(*t));
    struct coms_uart_priv* p = (struct coms_uart_priv*)calloc(1, sizeof(*p));
    if (!t || !p) {
        free(t);
        free(p);
        return NULL;
    }
    p->cfg = *cfg;
    t->ops = &s_uart_ops;
    t->name = cfg->dev;
    t->impl = p;
    return t;
}