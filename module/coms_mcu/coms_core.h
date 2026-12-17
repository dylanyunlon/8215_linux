#ifndef __COMS_CORE_H__
#define __COMS_CORE_H__

/**
 * @file coms_core.h
 * @brief MCU 通信框架 -- 协议常量 + 帧编解码 + 静态池（内部头）
 *
 * 帧: 0x8E | MsgID(2) | Flags(1) | Seq(2) | Len(2) |
 *     Timestamp(4) | Payload(N) | CheckSum(1) | 0x8E
 * 多字节字段均为大端；Len=4+N，未转义总长=Len+10=N+14。
 * CheckSum 对 MsgID 至 Payload（不含帧头尾）逐字节 XOR。
 * 计算校验后，除头尾外0x8E转为0x8D 0x01，0x8D转为0x8D 0x02。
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
#define COMS_HEAD            0x8E
#define COMS_TAIL            0x8E
#define COMS_ESCAPE          0x8D
#define COMS_WIRE_MAX_LEN    (2 * (MW_MCU_COM_MSG_MAX_LEN - 2) + 2)
#define COMS_CMD_H_ADDR      1
#define COMS_CMD_L_ADDR      2
#define COMS_FLAGS_ADDR      3
#define COMS_SEQ_H_ADDR      4
#define COMS_SEQ_L_ADDR      5
#define COMS_LEN_H_ADDR      6
#define COMS_LEN_L_ADDR      7
#define COMS_TIMESTAMP_ADDR  8
#define COMS_TIMESTAMP_LEN   4
#define COMS_DATA_START      12
#define COMS_HEADER_LEN      8
#define COMS_FRAME_OVERHEAD  10
#define COMS_MAX_PAYLOAD     (MW_MCU_COM_MSG_MAX_LEN - MW_MCU_COM_MSG_MIN_LEN)

static inline uint16_t coms_frame_body_len(const uint8_t* buf) {
    return (uint16_t)((uint16_t)buf[COMS_LEN_H_ADDR] << 8 |
                      buf[COMS_LEN_L_ADDR]);
}

/* ---- 云通达协议 MsgID（Payload 布局需按各消息定义单独适配）---- */
#define COMS_CMD_SHAKE_HANDS       0x0001 /* MCU->SoC: 空Payload握手请求 */
#define COMS_CMD_HEARTBEAT         0x0002 /* MCU->SoC: 在线后每2s发送空Payload心跳 */
#define COMS_CMD_ACK_SHAKE_HANDS   0x8001 /* SoC->MCU: 握手应答，原MsgID/Seq及Result */
#define COMS_CMD_BATTERY_INFO      0x0012 /* MCU->SoC: SOC、SOH、母线/设备电压、温度 */
#define COMS_CMD_NETWORK_INFO      0x0013 /* MCU->SoC: 4G信号、注册状态、LinkState */
#define COMS_CMD_NFC_EVENT         0x0014 /* MCU->SoC: NFC刷卡事件 */
#define COMS_CMD_GPS_INFO          0x0015 /* MCU->SoC: GPS定位数据 */
#define COMS_CMD_EEPROM_RESPONSE   0x0016 /* MCU->SoC: EEPROM操作响应 */
#define COMS_CMD_VER_INFO          0x0017 /* MCU->SoC: 模块信息查询响应，含版本/ICCID/IMEI */
#define COMS_CMD_IMU_INFO          0x0018 /* MCU->SoC: IMU数据上传 */
#define COMS_CMD_TIME_STABLE       0x0019 /* MCU->SoC: 系统时间稳定通知 */
#define COMS_CMD_CAN_STATUS        0x001A /* MCU->SoC: CAN简化状态上传 */
#define COMS_CMD_FAST_VEHICLE_DATA 0x0110 /* MCU->SoC: 快速车辆数据(CAN快速显示数据) */
#define COMS_CMD_VEHICLE_EVENT     0x0111 /* MCU->SoC: 车辆事件(车辆状态和故障事件)与控制结果 */
#define COMS_CMD_KEY_EVENT         0x0112 /* MCU->SoC: K1～K5 按键事件 */
#define COMS_CMD_RADAR_DATA        0x0113 /* MCU->SoC: 前/后向雷达数据，周期上报 */
#define COMS_CMD_GENERAL_ACK       0x8000 /* 双向: 通用应答，携带原MsgID/Seq及Result */
#define COMS_CMD_SHUTDOWN          0x8009 /* SoC->MCU: 远程开关机，替代旧关机命令 */
#define COMS_CMD_SECURITY_CTRL     0x800A /* SoC->MCU: 设防、解防、寻车 */
#define COMS_CMD_EEPROM_CONFIG     0x800B /* SoC->MCU: EEPROM用户配置读写 */
#define COMS_CMD_REQ_VER           0x800C /* SoC->MCU: 模块版本、ICCID、IMEI查询 */
#define COMS_CMD_VEHICLE_CTRL      0x800D /* SoC->MCU: 档位、大灯控制 */
#define COMS_CMD_CAN_DATA_WRITE    0x800E /* SoC->MCU: 下发仪表数据项至 CAN */
#define COMS_CMD_REQ_CAN_STATUS    0x801A /* SoC->MCU: CAN状态查询请求 */

/* EEPROM Key的长度/取值约束，发送与响应解析共用。 */
static inline int coms_eeprom_value_length(uint8_t key) {
    switch (key) {
        case 0x01: case 0x02: case 0x04: return 1;
        case 0x03: return 2;
        default: return -1;
    }
}

static inline bool coms_eeprom_value_valid(uint8_t key, uint16_t value) {
    switch (key) {
        case 0x01: return value <= 255;
        case 0x02: case 0x04: return value <= 1;
        case 0x03: return true;
        default: return false;
    }
}

/* ---- 消息（静态池实体）---- */
typedef struct {
    uint8_t buffer[MW_MCU_COM_MSG_MAX_LEN];
} coms_mcu_msg_t;

/* ---- 消息池 ---- */
coms_mcu_msg_t* coms_pool_alloc(void);
void coms_pool_free(coms_mcu_msg_t* msg);

/* ---- 帧编解码 ---- */
/* 以下编解码接口操作未转义帧（内部仍保留头尾，便于业务偏移统一）。 */
uint8_t coms_calc_crc(const uint8_t* buf); /* MsgID 至 Payload XOR */
/* buf 容量须 >= datalen+14；datalen 仅为 Payload 长度。 */
int coms_frame_encode_ex(uint8_t* buf, uint16_t cmd, uint8_t flags,
                         uint16_t seq, uint32_t timestamp,
                         uint16_t datalen, const uint8_t* data);
/* Flags=0，自动分配 Seq 并获取 UTC；返回总长=datalen+14。 */
int coms_frame_encode(uint8_t* buf, uint16_t cmd, uint16_t datalen,
                      const uint8_t* data);
int coms_frame_check(const uint8_t* buf, int total_len); /* 0=合法 */
/* 不支持源/目标重叠；返回实际长度，容量不足/转义非法/校验失败返回-1。
 * escape 输入为已计算校验的原始帧；unescape 输出为校验通过的原始帧。 */
int coms_frame_escape(const uint8_t* raw, int len, uint8_t* wire, int cap);
int coms_frame_unescape(const uint8_t* wire, int len, uint8_t* raw, int cap);

/* ---- 发送入口（组帧并入 tx 队列）---- */
int coms_send_frame(uint16_t cmd, uint16_t datalen, const uint8_t* data);

/* ---- 当前传输句柄（解析/自检用）---- */
coms_transport_t* coms_transport_get(void);

/* ---- 握手状态更新（握手应答入队后调用）---- */
void coms_handshake_success(void);
#if MW_MCU_COM_TRANSPORT == 0
void coms_heartbeat_success(void);
#endif

/* ---- 解析分发（coms_parse.c 实现）---- */
void coms_parse_dispatch(const uint8_t* buf, uint16_t cmd, uint16_t datalen);

#else
/* disabled: 桩由调用点经 coms_mcu.h 的空转内联兜底 */
#endif

#ifdef __cplusplus
}
#endif
#endif /* __COMS_CORE_H__ */
