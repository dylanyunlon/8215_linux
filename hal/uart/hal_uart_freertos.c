/** 极简 UART HAL -- freertos 板级回调后端
 * 本后端无内置驱动路径：仅提供句柄化管理，setup/收发全部经板级操作表
 * （BSP 桥接 xUartOpen/iUartWrite 等 SDK 串口驱动）。未注册板级回调时操作返回 -1。*/
#include "hal_uart.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HAL_UART_NAME_MAX 16

struct hal_uart {
    char name[HAL_UART_NAME_MAX];
};

static const hal_uart_ops_t* s_board_ops = NULL;

void hal_uart_register_board(const hal_uart_ops_t* ops) { s_board_ops = ops; }

const char* hal_uart_name(const hal_uart_t* h) { return h ? h->name : NULL; }

hal_uart_t* hal_uart_open(const char* name) {
    if (!name || !name[0]) return NULL;
    struct hal_uart* h = (struct hal_uart*)calloc(1, sizeof(*h));
    if (!h) return NULL;
    snprintf(h->name, sizeof(h->name), "%s", name);
    return h;
}

void hal_uart_close(hal_uart_t* h) { free(h); }

int hal_uart_setup(hal_uart_t* u, uint32_t baud, int bits, int parity,
                   int stops, int flowctl) {
    if (!u) return -1;
    return (s_board_ops && s_board_ops->setup)
               ? s_board_ops->setup(u, baud, bits, parity, stops, flowctl)
               : -1;
}

int hal_uart_write(hal_uart_t* u, const uint8_t* data, int len,
                   uint32_t timeout_ms) {
    if (!u || !data || len <= 0) return -1;
    return (s_board_ops && s_board_ops->write)
               ? s_board_ops->write(u, data, len, timeout_ms) : -1;
}

int hal_uart_read(hal_uart_t* u, uint8_t* data, int len, uint32_t timeout_ms) {
    if (!u || !data || len <= 0) return -1;
    return (s_board_ops && s_board_ops->read)
               ? s_board_ops->read(u, data, len, timeout_ms) : -1;
}

void hal_uart_flush(hal_uart_t* u) {
    if (!u) return;
    if (s_board_ops && s_board_ops->flush) s_board_ops->flush(u);
}
