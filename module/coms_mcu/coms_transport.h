#ifndef __COMS_TRANSPORT_H__
#define __COMS_TRANSPORT_H__

/**
 * @file coms_transport.h
 * @brief MCU 通信中立传输接口 -- UART/SPI 双兼容的总线抽象
 *
 * coms_core 只依赖本接口（open/close/write/read/flush/transact），不关心
 * 底层是 UART 还是 SPI。流式接口(write/read)服务 UART 收发线程；
 * transact(一次 CS 事务的定长全双工交换)服务 SPI 主机模型：
 * 发通用请求帧 -> 定长读从机帧头/帧体。厂商实现（coms_uart.c /
 * coms_spi.c）各自包装 hal_uart / hal_spi；UART 实现不填 transact。
 *
 * timeouts 语义同 OSAL：OSAL_WAIT_FOREVER=永久阻塞，0=不等待。
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/** 传输句柄（coms_*_transport_create 获取；impl 为底层 HAL 句柄） */
typedef struct coms_transport coms_transport_t;

/** 传输操作表 */
typedef struct {
    int (*open)(coms_transport_t* t);                      /* 打开+配置链路 */
    void (*close)(coms_transport_t* t);                    /* 关闭 */
    int (*write)(coms_transport_t* t, const uint8_t* b, int len,
                 uint32_t timeout_ms);                     /* 返回实发字节/0 */
    int (*read)(coms_transport_t* t, uint8_t* b, int len,
                uint32_t timeout_ms);                      /* 返回实收字节/0 */
    void (*flush)(coms_transport_t* t);                    /* 丢弃缓冲 */
    /* SPI 专用: 一次 CS 事务内的全双工交换。tx/rx 至少给一侧:
     *   只 tx        -> 纯写(发请求帧), 返回实发字节
     *   只 rx        -> 纯读(收帧头/帧体), 返回实收字节
     *   tx+rx        -> 时钟出 max(tx_len, rx_len) 字节, tx 不足补 0xFF,
     *                   返回实收发字节(校准点: 整帧单 CS 由调试阶段定)
     * UART 实现不填(NULL), 经 coms_transport_transact 调用得 -1。 */
    int (*transact)(coms_transport_t* t, const uint8_t* tx, int tx_len,
                    uint8_t* rx, int rx_len, uint32_t timeout_ms);
} coms_transport_ops_t;

struct coms_transport {
    const coms_transport_ops_t* ops;
    const char* name;   /* 通道名(诊断) */
    void* impl;         /* hal_uart_t* / hal_spi_t* */
};

/* ---- 传输参数 ---- */
typedef struct {
    const char* dev;    /* 设备名 /dev/ttyS1 或板级名 */
    uint32_t baud;
    int bits;           /* 数据位 5-8 */
    int parity;         /* 0无 1奇 2偶 */
    int stops;          /* 1/2 */
    int flowctl;        /* 0无 1硬(CRTSCTS) */
} coms_uart_cfg_t;

typedef struct {
    const char* dev;    /* /dev/spidevB.C 或板级名 */
    int mode;           /* 0-3 */
    int bits;           /* 8 */
    uint32_t speed_hz;
} coms_spi_cfg_t;

/* ---- 厂商工厂 ---- */
coms_transport_t* coms_uart_transport_create(const coms_uart_cfg_t* cfg);
coms_transport_t* coms_spi_transport_create(const coms_spi_cfg_t* cfg);

/* ---- 便捷转发（coms_core 用）---- */
static inline int coms_transport_write(coms_transport_t* t, const uint8_t* b,
                                       int len, uint32_t timeout_ms) {
    return (t && t->ops && t->ops->write)
               ? t->ops->write(t, b, len, timeout_ms) : -1;
}
static inline int coms_transport_read(coms_transport_t* t, uint8_t* b,
                                      int len, uint32_t timeout_ms) {
    return (t && t->ops && t->ops->read)
               ? t->ops->read(t, b, len, timeout_ms) : -1;
}
static inline int coms_transport_transact(coms_transport_t* t,
                                          const uint8_t* tx, int tx_len,
                                          uint8_t* rx, int rx_len,
                                          uint32_t timeout_ms) {
    return (t && t->ops && t->ops->transact)
               ? t->ops->transact(t, tx, tx_len, rx, rx_len, timeout_ms) : -1;
}

#ifdef __cplusplus
}
#endif
#endif /* __COMS_TRANSPORT_H__ */