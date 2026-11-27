#ifndef __HAL_DUALARM_H__
#define __HAL_DUALARM_H__

/**
 * @file hal_dualarm.h
 * @brief 极简核间通信 HAL -- /dev/dualarm-dev 包装(16B 寄存器消息模型)
 *
 * 模型(对齐 drivers/misc/atc/dualarm + drv_dual.h 的 BIM2 SINFO 寄存器消息):
 *   - 消息定长 16B = 4×u32: header(module<<24|dir<<16|msg_id) + P2/P3/P4
 *   - send: ioctl(SENDFRAME) → HWSendMessage 写 group 寄存器 + 触发 TOCORISC
 *     中断(ARM2 收)。多写者安全(SoC 多线程发往 ARM2 不冲突)。
 *   - recv: ioctl(GETMESSAGE) → HWGetMessage 读并清 group 寄存器(ARM2→SoC)。
 *     **单消费者语义**: 同一 module group 只能有一个消费者。已被内核
 *     ISR 登记的 module(bootanimation/arm2system_service)不应再由本 HAL
 *     接收(会与内核 ISR 互相清寄存器、丢消息)。本 HAL 仅服务"内核未占"
 *     的 module(见 module/dualarm 的 group 占用约束 + dev_config 的
 *     MW_ARM2_COM_RX_MODULE)。全 module 路由收拢属 P1 arm2com 内核驱动范围。
 *   - mmap: 非缓存映射共享内存物理区(动画资源/backcar SHAREMEM/metazone)。
 *
 * ioctl 号与内核 dualarm.h 同源(复刻 CTL_CODE 以免引入内核头):
 *   FILE_DEVICE_DUALARM=0x0F73102D, METHOD_BUFFERED=0, FILE_ANY_ACCESS=0
 *   (ARM32 下与内核同式截断为 32bit, 二进制一致)
 *
 * 与 OSAL 解耦: 本层只依赖 <stdint.h>, 不含任何 OS 头。
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* ---- ioctl 号(与内核 dualarm.h 的 DUALARM_IOC_SEND/GETMESSAGE 等值) ---- */
#define HAL_DUALARM_FILE_DEVICE   0x0F73102Du
#define HAL_DUALARM_CTL_CODE(dt, fn, method, access) \
    (((uint32_t)(dt) << 16) | ((uint32_t)(access) << 14) | \
     ((uint32_t)(fn) << 2) | ((uint32_t)(method)))
#define HAL_DUALARM_IOC_SENDMESSAGE \
    HAL_DUALARM_CTL_CODE(HAL_DUALARM_FILE_DEVICE, 0x0101u, 0u, 0u)
#define HAL_DUALARM_IOC_GETMESSAGE \
    HAL_DUALARM_CTL_CODE(HAL_DUALARM_FILE_DEVICE, 0x0102u, 0u, 0u)

/** 16B 寄存器消息(header + 3 参数, 对齐 DUALARM_PARAM) */
typedef struct {
    uint32_t header;   /* module<<24 | dir<<16 | msg_id (dir: 1=ARM1->ARM2, 2=ARM2->ARM1) */
    uint32_t p2;
    uint32_t p3;
    uint32_t p4;
} hal_dualarm_msg_t;

/** 句柄(hal_dualarm_open 获取, hal_dualarm_close 释放; 内容后端私有) */
typedef struct hal_dualarm hal_dualarm_t;

/** 打开 /dev/dualarm-dev。dev 如 "/dev/dualarm-dev"; 失败返回 NULL */
hal_dualarm_t* hal_dualarm_open(const char* dev);

/** 关闭并释放句柄(传 NULL 安全) */
void hal_dualarm_close(hal_dualarm_t* h);

/** 发送 16B 消息(对应 HWSendMessage)。timeout_ms 预留(Linux ioctl 本身非阻塞,
 *  由上层 tx 线程串行化)。返回 0=成功, <0=失败 */
int hal_dualarm_send(hal_dualarm_t* h, const hal_dualarm_msg_t* msg,
                     uint32_t timeout_ms);

/** 接收 16B 消息(对应 HWGetMessage, 读并清指定 module 的 group)。
 *  module 指定要读的 module id(须为内核未占的 group, 见文件头约束)。
 *  timeout_ms: 0=不等待(单次 ioctl), 其它=按 10ms 步进轮询至超时。
 *  返回 0=收到有效消息(header!=0), <0=超时/无数据/错误。
 *  注意: HWGetMessage 对空 group 读得 header=0, 视为"无消息"。 */
int hal_dualarm_recv(hal_dualarm_t* h, uint32_t module,
                     hal_dualarm_msg_t* msg, uint32_t timeout_ms);

/** 非缓存映射共享内存物理区(经 /dev/dualarm-dev 的 mmap)。
 *  phy_addr 须页对齐; 返回 0=成功(*out_vaddr 填映射地址), <0=失败 */
int hal_dualarm_mmap(hal_dualarm_t* h, uint32_t phy_addr, uint32_t size,
                     void** out_vaddr);

/** 取句柄对应设备名(诊断) */
const char* hal_dualarm_name(const hal_dualarm_t* h);

#ifdef __cplusplus
}
#endif
#endif /* __HAL_DUALARM_H__ */
