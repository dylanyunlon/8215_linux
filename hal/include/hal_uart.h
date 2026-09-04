#ifndef __HAL_UART_H__
#define __HAL_UART_H__

/**
 * @file hal_uart.h
 * @brief 极简 UART HAL -- 句柄 + 流收发模型（参照 Linux termios / RT-Thread uart）
 *
 * 模型（与 Linux 串口 / RT-Thread rt_device uart / FreeRTOS 驱动同构）：
 *   - hal_uart_open(name)  打开串口通道拿句柄；name 为板级通道名
 *     （Linux 映射 /dev/ttySx / ttyUSBx 或板级逻辑名，FreeRTOS/RT-Thread
 *     由板级操作表解释）。
 *   - hal_uart_setup()     配置链路层参数（波特率/数据位/校验/停止位/流控）。
 *   - hal_uart_write/read() 超时字节流收发；timeout_ms 语义同 OSAL：
 *     OSAL_WAIT_FOREVER(0xFFFFFFFF)=永久阻塞，0=不等待，其它=毫秒数。
 *     read 返回实收字节数（0=超时无数据）；write 返回实发字节数。
 *
 * 后端策略（板级回调优先，同 hal_i2c/hal_can 模式）：
 *   - Linux     : /dev/ttyS* + termios raw（懒打开，出错关 fd 自愈）
 *   - RT-Thread : 板级操作表（BSP 桥接 rt_device uart 框架）
 *   - FreeRTOS  : 板级操作表（BSP 桥接 xUartOpen/iUartWrite 等 SDK 驱动）
 *
 * 与 OSAL 解耦：本层只依赖 <stdint.h>，不包含任何 OS 头文件。
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/** 串口句柄（hal_uart_open 获取，hal_uart_close 释放；内容后端私有） */
typedef struct hal_uart hal_uart_t;

/** 板级 UART 操作表（write/read 返回实收发字节数，setup 返回 0=成功） */
typedef struct {
    int (*setup)(hal_uart_t* u, uint32_t baud, int bits, int parity,
                 int stops, int flowctl);
    int (*write)(hal_uart_t* u, const uint8_t* data, int len,
                 uint32_t timeout_ms);
    int (*read)(hal_uart_t* u, uint8_t* data, int len, uint32_t timeout_ms);
    void (*flush)(hal_uart_t* u);
} hal_uart_ops_t;

/** 打开串口通道。name 如 "/dev/ttyS1"/"uart1"；失败返回 NULL */
hal_uart_t* hal_uart_open(const char* name);

/** 关闭通道并释放句柄（传 NULL 安全） */
void hal_uart_close(hal_uart_t* u);

/** 配置链路层参数。baud=波特率;bits=数据位(5-8);parity=0无/1奇/2偶;
 * stops=停止位(1/2);flowctl=流控(0无/1软RTSCTS)。返回 0=成功 */
int hal_uart_setup(hal_uart_t* u, uint32_t baud, int bits, int parity,
                   int stops, int flowctl);

/** 发送最多 len 字节，返回实发字节数（0=超时/失败） */
int hal_uart_write(hal_uart_t* u, const uint8_t* data, int len,
                   uint32_t timeout_ms);

/** 接收最多 len 字节，返回实收字节数（0=超时无数据） */
int hal_uart_read(hal_uart_t* u, uint8_t* data, int len, uint32_t timeout_ms);

/** 丢弃收发缓冲 */
void hal_uart_flush(hal_uart_t* u);

/** 取句柄对应的通道名（板级回调区分通道用） */
const char* hal_uart_name(const hal_uart_t* u);

/** 注册板级操作表（覆盖后端默认实现；传 NULL 恢复默认） */
void hal_uart_register_board(const hal_uart_ops_t* ops);

#ifdef __cplusplus
}
#endif
#endif /* __HAL_UART_H__ */
