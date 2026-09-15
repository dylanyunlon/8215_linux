/**
 * @file hal_dualarm_linux.c
 * @brief hal_dualarm 的 Linux 实现 -- 包装 /dev/dualarm-dev
 *
 * 打开 /dev/dualarm-dev, send/recv 走 ioctl(SENDFRAME/GETMESSAGE),
 * mmap 走 miscdevice 的 remap_pfn_range(非缓存)。符合 hal_dualarm 中立接口,
 * 使 module/dualarm 对底层无感知。
 *
 * 不随 MW_ARM2_COM_ENABLE 裁剪: 只依赖常编的 open/ioctl/mmap,
 * 禁用时对应工厂未被 module/dualarm 引用, .a 中不会被链入。
 */
#include "hal_dualarm.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <errno.h>

struct hal_dualarm {
    int fd;            /* /dev/dualarm-dev 句柄, -1=未开 */
    char name[32];     /* 设备名(诊断) */
};

#ifndef HAL_DUALARM_RECV_STEP_MS
#define HAL_DUALARM_RECV_STEP_MS 10u  /* recv 轮询步进(ms) */
#endif

hal_dualarm_t* hal_dualarm_open(const char* dev) {
    if (!dev || !dev[0]) return NULL;
    hal_dualarm_t* h = (hal_dualarm_t*)calloc(1, sizeof(*h));
    if (!h) return NULL;
    h->fd = open(dev, O_RDWR);
    if (h->fd < 0) {
        free(h);
        return NULL;
    }
    snprintf(h->name, sizeof(h->name), "%s", dev);
    return h;
}

void hal_dualarm_close(hal_dualarm_t* h) {
    if (!h) return;
    if (h->fd >= 0) close(h->fd);
    free(h);
}

int hal_dualarm_send(hal_dualarm_t* h, const hal_dualarm_msg_t* msg,
                     uint32_t timeout_ms) {
    (void)timeout_ms; /* ioctl 本身非阻塞; 上层 tx 线程串行化 */
    if (!h || h->fd < 0 || !msg) return -1;
    /* SENDMESSAGE: 内核 copy_from_user(user_buf, arg, 4×u32) -> HWSendMessage */
    hal_dualarm_msg_t m = *msg;
    if (ioctl(h->fd, HAL_DUALARM_IOC_SENDMESSAGE, &m) < 0) return -1;
    return 0;
}

int hal_dualarm_recv(hal_dualarm_t* h, uint32_t module,
                     hal_dualarm_msg_t* msg, uint32_t timeout_ms) {
    if (!h || h->fd < 0 || !msg) return -1;
    /* GETMESSAGE 契约(修后): arg[0]=module_id 输入, 返回 arg[0..3]=消息。
     * HWGetMessage 对空 group 读得全 0(header=0) = 无消息。 */
    uint32_t elapsed = 0;
    while (1) {
        hal_dualarm_msg_t m;
        m.header = module; m.p2 = 0; m.p3 = 0; m.p4 = 0;
        if (ioctl(h->fd, HAL_DUALARM_IOC_GETMESSAGE, &m) < 0) return -1;
        if (m.header != 0) {
            *msg = m;
            return 0;
        }
        if (timeout_ms == 0) return -1;            /* 非阻塞, 单次即返 */
        if (elapsed >= timeout_ms) return -1;      /* 超时 */
        usleep(HAL_DUALARM_RECV_STEP_MS * 1000);
        elapsed += HAL_DUALARM_RECV_STEP_MS;
    }
}

int hal_dualarm_mmap(hal_dualarm_t* h, uint32_t phy_addr, uint32_t size,
                     void** out_vaddr) {
    if (!h || h->fd < 0 || !out_vaddr || size == 0) return -1;
    long psize = sysconf(_SC_PAGESIZE);
    if (psize <= 0) psize = 4096;
    uint32_t aligned = phy_addr & ~((uint32_t)psize - 1);
    uint32_t off_in = phy_addr - aligned;
    uint32_t maplen = size + off_in;
    void* p = mmap(NULL, maplen, PROT_READ | PROT_WRITE, MAP_SHARED,
                   h->fd, (off_t)aligned);
    if (p == MAP_FAILED) return -1;
    *out_vaddr = (char*)p + off_in;
    return 0;
}

const char* hal_dualarm_name(const hal_dualarm_t* h) {
    return h ? h->name : "(null)";
}
