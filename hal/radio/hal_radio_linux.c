/**
 * @file hal_radio_linux.c
 * @brief hal_radio 的 Linux 实现 -- 包装 /dev/fmradio(QN8035) 的 SID ioctl
 *
 *   写: ioctl(_IOC(_IOC_WRITE, sid, 0, len+1), buf)
 *   读: ioctl(_IOC(_IOC_READ,  sid, 0, cap+1), buf)   阻塞, 驱动上报才返回
 *   打断: pthread_kill(读线程, SIGUSR1) -> ioctl 返回 -1/EINTR(无 SA_RESTART)
 *
 * 为什么用信号: 驱动读 ioctl 阻塞在内核等待队列上, 没有超时参数; 而 OSAL 线程
 * 创建即 detach(无 join), 停线程只能靠信号打断阻塞读。SIGUSR1 空处理在本层
 * 安装(不能用 SIG_IGN: 只有装处理函数才会让 ioctl 返回 EINTR 而非自动重启)。
 *
 * 不随 MW_RADIO_ENABLE 裁剪: 只依赖常编的 open/ioctl/pthread, 禁用时对应
 * 符号未被 module/radio 引用, 在 .a 中不会被链入。
 */
#include "hal_radio.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <pthread.h>
#include <sys/ioctl.h>

#if defined(__has_include)
#  if __has_include(<linux/ioctl.h>)
#    include <linux/ioctl.h>     /* _IOC/_IOC_WRITE/_IOC_READ */
#  endif
#endif

/* 兜底定义：按内核 asm-generic/ioctl.h 的编码实现 _IOC，
 * 避免 sysroot 未安装 linux/ioctl.h 时无法编译；已定义时不重复定义。 */
#ifndef _IOC
#define _IOC_NRBITS    8
#define _IOC_TYPEBITS  8
#define _IOC_SIZEBITS  14
#define _IOC_DIRBITS   2
#define _IOC_NRSHIFT   0
#define _IOC_TYPESHIFT (_IOC_NRSHIFT + _IOC_NRBITS)
#define _IOC_SIZESHIFT (_IOC_TYPESHIFT + _IOC_TYPEBITS)
#define _IOC_DIRSHIFT  (_IOC_SIZESHIFT + _IOC_SIZEBITS)
#define _IOC_NONE      0U
#define _IOC_WRITE     1U
#define _IOC_READ      2U
#define _IOC(dir, type, nr, size)                         \
    (((dir) << _IOC_DIRSHIFT) | ((type) << _IOC_TYPESHIFT) | \
     ((nr) << _IOC_NRSHIFT) | ((size) << _IOC_SIZESHIFT))
#endif /* _IOC */

struct hal_radio {
    int          fd;        /* /dev/fmradio 句柄, -1=未开 */
    char         name[64];  /* 设备名(诊断) */
    volatile int aborting;  /* 1=已请求打断(此后读立即返回 -EINTR) */
    volatile unsigned long reader;  /* 正在阻塞读的线程 id(pthread_t), 0=无 */
};

/** SIGUSR1 空处理: 打断阻塞 ioctl 且不让进程退出 */
static void hal_radio_sigusr1(int sig) {
    (void)sig;
}

/** 安装 SIGUSR1 空处理(只需一次) */
static void hal_radio_install_sigusr1(void) {
    static int installed = 0;
    struct sigaction sa;

    if (installed) return;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = hal_radio_sigusr1;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;   /* 不带 SA_RESTART, 使 ioctl 返回 EINTR */
    sigaction(SIGUSR1, &sa, NULL);
    installed = 1;
}

hal_radio_t* hal_radio_open(const char* dev) {
    hal_radio_t* h;

    if (!dev || !dev[0]) return NULL;
    h = (hal_radio_t*)calloc(1, sizeof(*h));
    if (!h) return NULL;
    h->fd = open(dev, O_RDWR);
    if (h->fd < 0) {
        free(h);
        return NULL;
    }
    snprintf(h->name, sizeof(h->name), "%s", dev);
    hal_radio_install_sigusr1();
    return h;
}

void hal_radio_close(hal_radio_t* h) {
    if (!h) return;
    if (h->fd >= 0) close(h->fd);
    free(h);
}

int hal_radio_write(hal_radio_t* h, uint8_t sid, const uint8_t* buf, int len) {
    unsigned long cmd;
    int ret;

    if (!h || h->fd < 0 || !buf || len <= 0) return -EINVAL;
    cmd = _IOC(_IOC_WRITE, sid, 0, (unsigned)len + 1);  /* SID 在 ioctl type 域 */
    ret = ioctl(h->fd, cmd, buf);
    return (ret < 0) ? -errno : ret;
}

int hal_radio_read(hal_radio_t* h, uint8_t sid, uint8_t* buf, int cap) {
    unsigned long cmd;
    int ret;

    if (!h || h->fd < 0 || !buf || cap <= 0) return -EINVAL;
    if (h->aborting) return -EINTR;
    h->reader = (unsigned long)pthread_self();
    cmd = _IOC(_IOC_READ, sid, 0, (unsigned)cap + 1);
    ret = ioctl(h->fd, cmd, buf);
    h->reader = 0;
    if (ret < 0) return -errno;
    return ret;
}

void hal_radio_abort(hal_radio_t* h) {
    if (!h) return;
    h->aborting = 1;
    if (h->reader) pthread_kill((pthread_t)h->reader, SIGUSR1);
}

const char* hal_radio_name(const hal_radio_t* h) {
    return h ? h->name : "";
}
