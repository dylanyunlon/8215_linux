#ifndef __COMS_CORE_H__
#define __COMS_CORE_H__

/**
 * @file coms_core.h
 * @brief MCU 通信框架 -- 协议常量 + 帧编解码 + 静态池（内部头）
 *
 * 协议对齐《恒晨两轮车仪表soc与mcu通信协议》（参考 uart_communicate/hcn_uart_*）：
 *   帧: $$头(0x24) | ?[2],[3]=0x00,0x01 | cmd(4-5 大端) | len(6-7) |
 *       data(8..) | CRC(XOR BCC) | #尾(0x23)
 *   MIN_LEN=10, 总长=len+MIN_LEN。CRC 对 [0, len+MIN_LEN-3] 逐字节 XOR。
 */
#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "dev_config.h"
#include "coms_transport.h"

#if MW_MCU_COM_ENABLE

/* ---- 帧布局 ---- */
#define COMS_HEAD_1          0x24
#define COMS_HEAD_2          0x24
/* SPI 多帧标志: 第 2 帧头 bit7=1(0xA4)=还有数据, 0(0x24)=最后一包 */
#define COMS_HEAD_2_MORE     0xA4
#define COMS_TAIL            0x23
#define COMS_CMD_L_ADDR      4
#define COMS_CMD_H_ADDR      5
#define COMS_LEN_L_ADDR      6
#define COMS_LEN_H_ADDR      7
#define COMS_DATA_START      8

/* ---- 命令分区 ---- */
#define COMS_NORMAL_START_CMD  0x0000
#define COMS_NORMAL_END_CMD    0x0400
#define COMS_TIMING_START_CMD  0x0401
#define COMS_TIMING_END_CMD    0x0800
#define COMS_UPDATE_START_CMD  0x1001
#define COMS_UPDATE_END_CMD    0x1400
#define COMS_SOC_REQ_START_CMD 0x8000
#define COMS_SOC_REQ_END_CMD   0x8400

/* ---- 常见命令 ---- */
#define COMS_CMD_SHAKE_HANDS        0x8000
#define COMS_CMD_ACK_SHAKE_HANDS    0x0001
#define COMS_CMD_ACC_STATE          0x0002
#define COMS_CMD_REQ_VER            0x8004
#define COMS_CMD_VER_INFO           0x0006
#define COMS_CMD_ODO_INFO           0x0008
#define COMS_CMD_TRIP_INFO          0x0009
#define COMS_CMD_SET_TIME           0x8001
#define COMS_CMD_SET_ODO            0x9002
#define COMS_CMD_REQ_ODO            0x9003
#define COMS_CMD_SET_TRIP_A         0x9004
#define COMS_CMD_SET_TRIP_B         0x9005
#define COMS_CMD_REQ_TRIP           0x9006
#define COMS_CMD_CLR_SUB_MILEAGE    0x8007
#define COMS_CMD_CLR_EEPROM         0x8008
#define COMS_CMD_CHECKSELF          0x8005
#define COMS_CMD_SHUTDOWN           0x8003
#define COMS_CMD_CTRL_SYSTEM_MODE   0x8006

/* ---- SoC->MCU 占位下发命令(cmd 码为建议值, 待恒晨协议校对后仅替换宏值;
 * 实现见 coms_send.c) ---- */
#define COMS_CMD_SET_GEAR           0x9007 /* u8 档位(按键调节后通知控制器) */
#define COMS_CMD_SET_DRIVE_MODE     0x9008 /* u8 骑行模式 0:normal 1:eco 2:sport */
#define COMS_CMD_LIGHT_CTRL         0x9009 /* u8 灯 id + u8 开关(自动大灯/远近光/位置灯) */
#define COMS_CMD_FIND_VEHICLE       0x900A /* 无参: 寻车触发(闪灯鸣笛 10s, MCU 执行) */
#define COMS_CMD_PASSWORD_RESULT    0x900B /* u8 密码验证结果 1:ok 0:fail(密码上电) */

/* ==================== 协议校对清单(下行 SoC->MCU) ====================
 * 本文件全部下行命令均实现于 coms_send.c; 按恒晨协议逐条核对状态:
 *
 *  A. 已定/已实现(13): 0x8000 SHK / 0x8001 SET_TIME / 0x8003 SHUTDOWN /
 *     0x8004 REQ_VER / 0x8005 CHECKSELF / 0x8006 CTRL_SYSTEM_MODE /
 *     0x8007 CLR_SUB_MILEAGE / 0x8008 CLR_EEPROM / 0x9002 SET_ODO /
 *     0x9003 REQ_ODO / 0x9004,05 SET_TRIP_A/B / 0x9006 REQ_TRIP
 *
 *  B. 占位待校对(5) — cmd 码/payload 为建议值, 需与 MCU 端协议逐条对齐:
 *     0x9007 SET_GEAR / 0x9008 SET_DRIVE_MODE / 0x9009 LIGHT_CTRL /
 *     0x900A FIND_VEHICLE / 0x900B PASSWORD_RESULT
 *
 *  C. 上行 MCU->SoC(0x0001-0x0211, 见 RPT_*) 亦为建议格式, 待校对。
 *  D. 依赖恒晨协议全集(含 CAN 数据经 SPI 转发命令表 + SPI 门铃 3 占位),
 *     见《产品功能清单SoC端分析与中间件实现规划》§6。
 * ==================================================================== */

/* ---- MCU->SoC 状态上报命令(占位: cmd 码与 payload 布局均为建议格式,
 * 待恒晨协议校对后仅替换宏值; 发布映射见 coms_parse.c) ---- */
#define COMS_CMD_RPT_LIGHTS      0x0200 /* u16 BE 灯组位图(见 RPT_LIGHT_BIT_*) */
#define COMS_CMD_RPT_SPEED       0x0201 /* u16 BE 车速 km/h */
#define COMS_CMD_RPT_RPM         0x0202 /* u16 BE 电机转速 rpm */
#define COMS_CMD_RPT_SOC         0x0203 /* u8 电量 0-100% */
#define COMS_CMD_RPT_TEMP        0x0204 /* u8 电池℃ + u8 控制器℃ */
#define COMS_CMD_RPT_GEAR        0x0205 /* u8 档位 */
#define COMS_CMD_RPT_DRIVE_MODE  0x0206 /* u8 骑行模式 0:normal 1:eco 2:sport */
#define COMS_CMD_RPT_NET_SIGNAL  0x0207 /* u8 4G 格 0-4 + u8 GPS 格 0-3 */
#define COMS_CMD_RPT_BATT_LOW    0x0208 /* u8 低电量提醒 0/1 */
#define COMS_CMD_RPT_CHARGE      0x0209 /* u8 充电器连接 + u8 充电中 */
#define COMS_CMD_RPT_ARM         0x020A /* u8 设防状态 + u8 Ready */
#define COMS_CMD_RPT_FAULT       0x020B /* u8 级别 + u16 BE 故障码 */
#define COMS_CMD_RPT_RADAR       0x020C /* u16 BE 位图 bit0 FCW/1 BSD/2 LCA/3 RCW */
#define COMS_CMD_RPT_MOTION      0x020D /* u8 异动报警 0/1 */
#define COMS_CMD_RPT_HELMET      0x020E /* u8 头盔1 + u8 头盔2 */
#define COMS_CMD_RPT_DVR         0x020F /* u8 录像状态 0/1 */
#define COMS_CMD_RPT_HEART       0x0210 /* u16 BE 心率 bpm(预留) */
#define COMS_CMD_RPT_TPMS        0x0211 /* u8 位 + u16 BE 压力 kPa + u8 温度℃ */

/* ---- 消息（静态池实体）---- */
typedef struct {
    uint8_t buffer[MW_MCU_COM_MSG_MAX_LEN];
} coms_mcu_msg_t;

/* ---- 消息池 ---- */
coms_mcu_msg_t* coms_pool_alloc(void);
void coms_pool_free(coms_mcu_msg_t* msg);

/* ---- 帧编解码 ---- */
uint8_t coms_calc_crc(const uint8_t* buf);                 /* 对 [.. len+7] XOR */
int coms_frame_encode(uint8_t* buf, uint16_t cmd, uint16_t datalen,
                      const uint8_t* data);                 /* 返回总长 = datalen+MIN_LEN */
int coms_frame_check(const uint8_t* buf, int total_len);    /* 0=合法 */

/* ---- 发送入口（组帧并入 tx 队列）---- */
int coms_send_frame(uint16_t cmd, uint16_t datalen, const uint8_t* data);

/* ---- 当前传输句柄（解析/自检用）---- */
coms_transport_t* coms_transport_get(void);

/* ---- 握手通知（解析线程 ACK 后调用，停止心跳重试）---- */
void coms_handshake_success(void);

/* ---- 解析分发（coms_parse.c 实现）---- */
void coms_parse_dispatch(const uint8_t* buf, uint16_t cmd, uint16_t datalen);

#else
/* disabled: 桩由调用点经 coms_mcu.h 的空转内联兜底 */
#endif

#ifdef __cplusplus
}
#endif
#endif /* __COMS_CORE_H__ */