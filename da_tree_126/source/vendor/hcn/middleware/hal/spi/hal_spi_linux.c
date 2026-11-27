/** 极简 SPI HAL -- Linux spidev 后端（板级回调优先）
 *
 * 默认走 /dev/spidevB.C：open + SPI_IOC_WR_* 设模式/位宽/时钟，
 * 单段 struct spi_ioc_transfer + SPI_IOC_MESSAGE(1) 一次性全双工收发。
 * fd 懒打开自愈：出错（器件拔开/控制器未就绪）关 fd 下次重试。
 */
#include "hal_spi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>

struct hal_spi {
    char name[HAL_SPI_NAME_MAX];
    int mode, bits;
    uint32_t speed_hz;
    int fd; /* -1=未打开（懒打开/出错自愈后重开） */
};

static const hal_spi_ops_t* s_board_ops = NULL;

void hal_spi_register_board(const hal_spi_ops_t* ops) { s_board_ops = ops; }

const char* hal_spi_name(const hal_spi_t* s) { return s ? s->name : NULL; }

hal_spi_t* hal_spi_open(const char* name) {
    if (!name || !name[0]) return NULL;
    struct hal_spi* s = (struct hal_spi*)calloc(1, sizeof(*s));
    if (!s) return NULL;
    snprintf(s->name, sizeof(s->name), "%s", name);
    s->mode = 0;
    s->bits = 8;
    s->speed_hz = 1000000;
    s->fd = -1;
    return s;
}

void hal_spi_close(hal_spi_t* s) {
    if (!s) return;
    if (s->fd >= 0) close(s->fd);
    free(s);
}

int hal_spi_setup(hal_spi_t* s, int mode, int bits, uint32_t speed_hz) {
    if (!s) return -1;
    s->mode = mode;
    s->bits = bits;
    if (speed_hz) s->speed_hz = speed_hz;
    if (s_board_ops && s_board_ops->setup)
        return s_board_ops->setup(s, mode, bits, s->speed_hz);
    if (s->fd < 0) return 0; /* 打开前仅记录参数 */

    if (ioctl(s->fd, SPI_IOC_WR_MODE, &s->mode) < 0) return -1;
    if (ioctl(s->fd, SPI_IOC_WR_BITS_PER_WORD, &s->bits) < 0) return -1;
    if (ioctl(s->fd, SPI_IOC_WR_MAX_SPEED_HZ, &s->speed_hz) < 0) return -1;
    return 0;
}

/** 懒打开 + 应用参数 */
static int spi_ensure_open(struct hal_spi* s) {
    if (s->fd >= 0) return 0;
    int fd = open(s->name, O_RDWR);
    if (fd < 0) return -1;
    if (ioctl(fd, SPI_IOC_WR_MODE, &s->mode) < 0 ||
        ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &s->bits) < 0 ||
        ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &s->speed_hz) < 0) {
        close(fd);
        return -1;
    }
    s->fd = fd;
    return 0;
}

int hal_spi_transfer(hal_spi_t* s, const uint8_t* tx, uint8_t* rx, int len,
                     uint32_t timeout_ms) {
    if (!s || len <= 0 || len > HAL_SPI_MSG_MAX) return -1;
    if (s_board_ops && s_board_ops->transfer)
        return s_board_ops->transfer(s, tx, rx, len, timeout_ms);
    if (spi_ensure_open(s) != 0) return -1;

    struct spi_ioc_transfer xr;
    memset(&xr, 0, sizeof(xr));
    xr.tx_buf = (unsigned long)tx; /* 0=NULL=写0 */
    xr.rx_buf = (unsigned long)rx; /* 0=NULL=丢弃 */
    xr.len = (unsigned int)len;
    xr.speed_hz = s->speed_hz;
    xr.bits_per_word = s->bits;
    xr.delay_usecs = 0;

    /* 有限超时经 poll 提前拦截（spidev ioctl 本身同步完成） */
    if (timeout_ms != 0 && timeout_ms != 0xFFFFFFFFu) {
        struct pollfd p = {s->fd, POLLOUT, 0};
        int r = poll(&p, 1, (int)timeout_ms);
        if (r <= 0) return -1;
    }

    if (ioctl(s->fd, SPI_IOC_MESSAGE(1), &xr) < 0) {
        close(s->fd); /* 出错自愈 */
        s->fd = -1;
        return -1;
    }
    return len;
}

void hal_spi_flush(hal_spi_t* s) {
    if (!s) return;
    if (s_board_ops && s_board_ops->flush) { s_board_ops->flush(s); return; }
    /* 无内核冲刷概念：为空实现 */
}
