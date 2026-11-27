/** 极简 UART HAL -- Linux termios 串口后端（板级回调优先）
 *
 * 默认走标准 /dev/ttyS* / /dev/ttyUSB* + termios raw。fd 懒打开：首次
 * 收发才 open；出错（设备拔开/缓冲满）关 fd 自愈，下次调用重开。
 * 读超时用 select()，写超时用 poll(POLLOUT)+write，语义对齐 OSAL
 * （OSAL_WAIT_FOREVER=永久阻塞，0=不等待）。
 */
#include "hal_uart.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include <termios.h>
#include <sys/select.h>
#include <sys/time.h>
#include <poll.h>

#define HAL_UART_NAME_MAX 16
#define HAL_UART_WAIT_FOREVER 0xFFFFFFFFu /* 同 OSAL_WAIT_FOREVER */

struct hal_uart {
    char name[HAL_UART_NAME_MAX];
    int fd; /* -1=未打开（懒打开/出错自愈后重开） */
};

static const hal_uart_ops_t* s_board_ops = NULL;

void hal_uart_register_board(const hal_uart_ops_t* ops) { s_board_ops = ops; }

const char* hal_uart_name(const hal_uart_t* u) { return u ? u->name : NULL; }

/** 懒打开串口设备（O_RDWR|O_NOCTTY|O_NONBLOCK），设 raw 属性 */
static int uart_ensure_open(struct hal_uart* u) {
    if (u->fd >= 0) return 0;

    int fd = open(u->name, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) return -1;

    struct termios t;
    if (tcgetattr(fd, &t) < 0) {
        close(fd);
        return -1;
    }
    cfmakeraw(&t);
    t.c_cflag |= CLOCAL | CREAD;
    t.c_cc[VMIN] = 1;   /* 读最少 1 字节 */
    t.c_cc[VTIME] = 0;  /* 超时由 select 驱动 */
    if (tcsetattr(fd, TCSANOW, &t) < 0) {
        close(fd);
        return -1;
    }

    u->fd = fd;
    return 0;
}

hal_uart_t* hal_uart_open(const char* name) {
    if (!name || !name[0]) return NULL;
    struct hal_uart* u = (struct hal_uart*)calloc(1, sizeof(*u));
    if (!u) return NULL;
    snprintf(u->name, sizeof(u->name), "%s", name);
    u->fd = -1;
    return u;
}

void hal_uart_close(hal_uart_t* u) {
    if (!u) return;
    if (u->fd >= 0) close(u->fd);
    free(u);
}

int hal_uart_setup(hal_uart_t* u, uint32_t baud, int bits, int parity,
                   int stops, int flowctl) {
    if (!u) return -1;
    if (s_board_ops && s_board_ops->setup)
        return s_board_ops->setup(u, baud, bits, parity, stops, flowctl);
    if (uart_ensure_open(u) != 0) return -1;

    struct termios t;
    if (tcgetattr(u->fd, &t) < 0) return -1;
    speed_t sp;
    switch (baud) {
        case 1200:    sp = B1200;    break;
        case 2400:    sp = B2400;    break;
        case 4800:    sp = B4800;    break;
        case 9600:    sp = B9600;    break;
        case 19200:   sp = B19200;   break;
        case 38400:   sp = B38400;   break;
        case 57600:   sp = B57600;   break;
        case 115200:  sp = B115200;  break;
        case 230400:  sp = B230400;  break;
        case 460800:  sp = B460800;  break;
        case 921600:  sp = B921600;  break;
        default:      sp = B115200;  break;
    }
    cfsetispeed(&t, sp);
    cfsetospeed(&t, sp);

    t.c_cflag &= ~(CSIZE | PARENB | PARODD | CSTOPB | CRTSCTS);
    switch (bits) {
        case 7:  t.c_cflag |= CS7; break;
        case 8:  t.c_cflag |= CS8; break;
        default: t.c_cflag |= CS8; break;
    }
    if (parity == 1) t.c_cflag |= PARENB | PARODD;
    else if (parity == 2) t.c_cflag |= PARENB;
    if (stops == 2) t.c_cflag |= CSTOPB;
#ifdef CRTSCTS
    if (flowctl) t.c_cflag |= CRTSCTS;
#endif

    return (tcsetattr(u->fd, TCSANOW, &t) < 0) ? -1 : 0;
}

/** 阻止等待可写（返回 0=可写, -1=超时/错误）；timeout==0 立即 */
static int wait_writable(int fd, uint32_t timeout_ms) {
    struct pollfd p = {fd, POLLOUT, 0};
    int msec = (timeout_ms == HAL_UART_WAIT_FOREVER) ? -1 : (int)timeout_ms;
    int r = poll(&p, 1, msec);
    if (r < 0) return -1;
    if (r == 0) return -1; /* 超时 */
    return (p.revents & POLLOUT) ? 0 : -1;
}

int hal_uart_write(hal_uart_t* u, const uint8_t* data, int len,
                   uint32_t timeout_ms) {
    if (!u || !data || len <= 0) return -1;
    if (s_board_ops && s_board_ops->write)
        return s_board_ops->write(u, data, len, timeout_ms);
    if (uart_ensure_open(u) != 0) return 0;
    if (wait_writable(u->fd, timeout_ms) != 0) return 0;

    ssize_t n = write(u->fd, data, (size_t)len);
    if (n < 0) {
        close(u->fd); /* 出错自愈 */
        u->fd = -1;
        return 0;
    }
    return (int)n;
}

int hal_uart_read(hal_uart_t* u, uint8_t* data, int len, uint32_t timeout_ms) {
    if (!u || !data || len <= 0) return -1;
    if (s_board_ops && s_board_ops->read)
        return s_board_ops->read(u, data, len, timeout_ms);
    if (uart_ensure_open(u) != 0) return 0;

    /* 用 select 实现超时；FOREVER=永久阻塞，0=非阻塞试探 */
    if (timeout_ms != 0) {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(u->fd, &set);
        struct timeval tv;
        tv.tv_sec = (time_t)(timeout_ms / 1000u);
        tv.tv_usec = (suseconds_t)((timeout_ms % 1000u) * 1000u);
        int s = (timeout_ms == HAL_UART_WAIT_FOREVER)
                    ? select(u->fd + 1, &set, NULL, NULL, NULL)
                    : select(u->fd + 1, &set, NULL, NULL, &tv);
        if (s <= 0) return 0; /* 超时/无数据 */
    }

    ssize_t n = read(u->fd, data, (size_t)len);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        close(u->fd); /* 出错自愈 */
        u->fd = -1;
        return 0;
    }
    return (int)n;
}

void hal_uart_flush(hal_uart_t* u) {
    if (!u) return;
    if (s_board_ops && s_board_ops->flush) { s_board_ops->flush(u); return; }
    if (u->fd >= 0) tcflush(u->fd, TCIOFLUSH);
}
