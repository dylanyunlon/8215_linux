/** 极简 SPI HAL -- freertos 板级回调后端
 * 本后端无内置驱动路径：仅提供句柄化管理，setup/收发全部经板级操作表
 * （BSP 桥接 xSpiOpen/xSpiTransfer 等 SDK SPI 驱动）。未注册板级回调时操作返回 -1。*/
#include "hal_spi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HAL_SPI_NAME_MAX 16

struct hal_spi {
    char name[HAL_SPI_NAME_MAX];
};

static const hal_spi_ops_t* s_board_ops = NULL;

void hal_spi_register_board(const hal_spi_ops_t* ops) { s_board_ops = ops; }

const char* hal_spi_name(const hal_spi_t* h) { return h ? h->name : NULL; }

hal_spi_t* hal_spi_open(const char* name) {
    if (!name || !name[0]) return NULL;
    struct hal_spi* h = (struct hal_spi*)calloc(1, sizeof(*h));
    if (!h) return NULL;
    snprintf(h->name, sizeof(h->name), "%s", name);
    return h;
}

void hal_spi_close(hal_spi_t* h) { free(h); }

int hal_spi_setup(hal_spi_t* s, int mode, int bits, uint32_t speed_hz) {
    if (!s) return -1;
    return (s_board_ops && s_board_ops->setup)
               ? s_board_ops->setup(s, mode, bits, speed_hz) : -1;
}

int hal_spi_transfer(hal_spi_t* s, const uint8_t* tx, uint8_t* rx, int len,
                     uint32_t timeout_ms) {
    if (!s || len <= 0) return -1;
    return (s_board_ops && s_board_ops->transfer)
               ? s_board_ops->transfer(s, tx, rx, len, timeout_ms) : -1;
}

void hal_spi_flush(hal_spi_t* s) {
    if (!s) return;
    if (s_board_ops && s_board_ops->flush) s_board_ops->flush(s);
}
