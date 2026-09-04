#ifndef __HAL_SPI_H__
#define __HAL_SPI_H__

/**
 * @file hal_spi.h
 * @brief 极简 SPI HAL -- 句柄 + 全双工事务模型（参照 Linux spidev）
 *
 * 模型（与 Linux spidev / RT-Thread rt_spi / FreeRTOS 驱动同构）：
 *   - hal_spi_open(name)   打开 SPI 通道拿句柄；name 为板级通道名
 *     （Linux 映射 /dev/spidevB.C，RT-Thread 按设备名 find，
 *     FreeRTOS 由板级回调解释）。
 *   - hal_spi_setup()      配置模式/位宽/时钟；CS 选择属通道固有属性。
 *   - hal_spi_transfer()   一次性全双工收发（tx 与 rx 等长，tx/rx 可空指针
 *     表示纯读/纯写）。半双工便捷入口在头文件内联组单段 transfer。
 *
 * 后端策略（板级回调优先，同 hal_i2c/hal_can 模式）：
 *   - Linux     : /dev/spidevB.C + SPI_IOC_MESSAGE ioctl（懒打开，自愈）
 *   - RT-Thread : 板级操作表（BSP 桥接 rt_spi 框架）
 *   - FreeRTOS  : 板级操作表（BSP 桥接 xSpiOpen/xSpiTransfer 等 SDK 驱动）
 *
 * 与 OSAL 解耦：本层只依赖 <stdint.h>，不包含任何 OS 头文件。
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h> /* NULL */

#define HAL_SPI_NAME_MAX 16   ///< 通道名缓冲长度
#define HAL_SPI_MSG_MAX  4096 ///< 单次事务最大字节(容纳 link_spi 多帧背靠背
                               ///<  txn_len<=4096; 与 link 层 LINK_FRAME_MAX=512
                               ///<  解耦, 帧上限由 link 状态机管)

/** SPI 句柄（hal_spi_open 获取，hal_spi_close 释放；内容后端私有） */
typedef struct hal_spi hal_spi_t;

/** 板级 SPI 操作表（transfer 返回实收发字节数(<0 失败)） */
typedef struct {
    int (*setup)(hal_spi_t* s, int mode, int bits, uint32_t speed_hz);
    int (*transfer)(hal_spi_t* s, const uint8_t* tx, uint8_t* rx, int len,
                    uint32_t timeout_ms);
    void (*flush)(hal_spi_t* s);
} hal_spi_ops_t;

/** 打开 SPI 通道。name 如 "spidev0.0"/"spi1.0"；失败返回 NULL */
hal_spi_t* hal_spi_open(const char* name);

/** 关闭通道并释放句柄（传 NULL 安全） */
void hal_spi_close(hal_spi_t* s);

/** 配置参数。mode=SPI 模式(CPOL|CPHA: 0-3)；bits=位宽(8)；speed_hz=时钟 */
int hal_spi_setup(hal_spi_t* s, int mode, int bits, uint32_t speed_hz);

/** 一次性全双工收发 len 字节。tx 或 rx 可为 NULL（保留位否则填0）。
 * 返回实收发字节数（<0 失败）。
 * timeout_ms 语义：spidev 的 SPI_IOC_MESSAGE 为同步阻塞 ioctl, timeout_ms
 *   仅作 poll(POLLOUT) 预检, 不保证硬超时; 高频小事务请走内核驱动/批量降频
 *   (见文档第六节)。板级回调后端可自行实现真正超时。 */
int hal_spi_transfer(hal_spi_t* s, const uint8_t* tx, uint8_t* rx, int len,
                     uint32_t timeout_ms);

/** 半双工写：组单段 transfer（rx=NULL）。返回 0 成功 */
static inline int hal_spi_write(hal_spi_t* s, const uint8_t* tx, int len,
                                uint32_t timeout_ms) {
    return (hal_spi_transfer(s, tx, NULL, len, timeout_ms) == len) ? 0 : -1;
}

/** 半双工读：组单段 transfer（tx=NULL，读 len 字节到 rx）。返回实收字节数 */
static inline int hal_spi_read(hal_spi_t* s, uint8_t* rx, int len,
                               uint32_t timeout_ms) {
    return hal_spi_transfer(s, NULL, rx, len, timeout_ms);
}

/** 丢弃缓冲 */
void hal_spi_flush(hal_spi_t* s);

/** 取句柄对应的通道名（板级回调区分通道用） */
const char* hal_spi_name(const hal_spi_t* s);

/** 注册板级操作表（覆盖后端默认实现；传 NULL 恢复默认） */
void hal_spi_register_board(const hal_spi_ops_t* ops);

#ifdef __cplusplus
}
#endif
#endif /* __HAL_SPI_H__ */
