#ifndef __HAL_RADIO_H__
#define __HAL_RADIO_H__

/**
 * @file hal_radio.h
 * @brief 极简收音机调谐器 HAL -- /dev/fmradio(QN8035) 的 SID ioctl 封装
 *
 * 模型:
 *   - hal_radio_open(dev)  : 打开设备节点拿句柄(Linux 映射 /dev/fmradio)。
 *   - hal_radio_write()    : ioctl(_IOC(_IOC_WRITE, sid, 0, len+1), buf);
 *                            buf[len-1] 为命令 tag(调用方填), 返回驱动返回值(tag)。
 *   - hal_radio_read()     : ioctl(_IOC(_IOC_READ, sid, 0, cap+1), buf), 阻塞读取,
 *                            驱动有上报才返回一帧报文(SID+载荷)。
 *   - hal_radio_abort()    : 打断正在阻塞的 read(向读线程发 SIGUSR1, 使 ioctl
 *                            返回 -EINTR)。用于停 reader 线程: OSAL 线程创建即
 *                            detach, 无 join/cancel 语义, 只能靠信号打断阻塞读。
 *
 * SID 编码在 ioctl 的 type 域, 故本层不内置任何 SID 常量 —— 由上层
 * (module/radio/radio_mw.h 的 RADIO_SID_*)传入, 保持 HAL 与协议解耦。
 *
 * 与 OSAL 解耦: 本层只依赖 <stdint.h>, 不含任何 OS 头文件。
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/** 调谐器句柄(hal_radio_open 获取, hal_radio_close 释放; 内容后端私有) */
typedef struct hal_radio hal_radio_t;

/** 打开设备节点。dev 如 "/dev/fmradio"; 失败返回 NULL */
hal_radio_t* hal_radio_open(const char* dev);

/** 关闭并释放句柄(传 NULL 安全) */
void hal_radio_close(hal_radio_t* h);

/** 写命令: buf[0..len-2]=载荷, buf[len-1]=tag(len>0)。
 *  返回驱动返回值(命令 tag, >=0), 失败返回负 errno */
int hal_radio_write(hal_radio_t* h, uint8_t sid, const uint8_t* buf, int len);

/** 读事件: 阻塞读取 sid 对应的上报报文到 buf(容量 cap)。
 *  返回读到的字节数(>0), 失败返回负 errno(-EINTR = 被 hal_radio_abort 打断) */
int hal_radio_read(hal_radio_t* h, uint8_t sid, uint8_t* buf, int cap);

/** 打断正在阻塞的 read(向读线程发 SIGUSR1)。传 NULL 安全。
 *  调用后该句柄上后续的读立即返回 -EINTR */
void hal_radio_abort(hal_radio_t* h);

/** 取句柄对应设备名(诊断) */
const char* hal_radio_name(const hal_radio_t* h);

#ifdef __cplusplus
}
#endif
#endif /* __HAL_RADIO_H__ */
