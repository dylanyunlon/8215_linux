#ifndef __COMS_MCU_H__
#define __COMS_MCU_H__

/**
 * @file coms_mcu.h
 * @brief MCU 通信模块(module/coms_mcu) -- 公开 API
 *
 * 与仪表 MCU 的通信框架(0x8E 帧/XOR CheckSum 协议)。总开关 MW_MCU_COM_ENABLE,
 * 传输编译期经 MW_MCU_COM_TRANSPORT 选定(0=UART 1=SPI, 参数组随传输关联)：
 *   UART: MCU发0x0001握手，SoC回0x8001；在线后MCU每2s发0x0002，SoC回0x8000。
 *   SPI : 板=主机/MCU=从机(GD32L235RBT6, MODE0)。从机拉低门铃 GPIO ->
 *         主机发通用请求帧(cmd 0x4000) -> transact 定长收帧; 单次最多
 *         MW_MCU_COM_SPI_MAX_FRAMES 帧，无帧或读失败时结束本轮。无自主心跳，
 *         首个有效帧判活。设备/GPIO 为占位值，调试板阶段校对(dev_config.h)。
 * 数据链路: MCU上报 -> coms_parse校验业务字段 -> vehicle_param(VEH_* key)。
 * 通用应答(0x8000)和充电器故障事件(0x0111)不入库，由 coms_mcu_set_event_cb() 接收。
 * 协议帧在中间件内部消费，不透传原始Payload。MsgID见coms_core.h。
 */
#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "dev_config.h"

/* ---- 运行统计(启用/禁用两分支共用类型) ---- */
typedef struct {
    uint32_t frames_ok;  /* 校验通过并进入接收队列的帧数 */
    uint32_t crc_err;    /* 帧校验失败(头/长/CRC/尾任一) */
    uint32_t pool_empty; /* 消息池耗尽导致丢帧 */
    uint32_t rx_drop;    /* 接收队列满导致丢帧 */
    uint32_t tx_drop;    /* 发送队列入队失败 */
    uint32_t tx_short;   /* 底层短写(未写完整帧) */
} coms_mcu_stats_t;
#define COMS_FLAG_ACK_REQ  0x01u
#define COMS_FLAG_RETRY    0x02u /* 重发帧保留原MsgID和Seq */
#define COMS_FLAG_EVENT    0x04u
#define COMS_FLAG_MASK     0x07u
/* 0x8000 Result；SoC自动应答只发送COMS_ACK_SUCCESS。 */
#define COMS_ACK_SUCCESS             0x00u /* 成功 */
#define COMS_ACK_FAILURE             0x01u /* MCU执行失败或资源错误 */
#define COMS_ACK_UNSUPPORTED         0x02u /* 消息号或协议版本不支持 */
#define COMS_ACK_INVALID_PARAM       0x03u /* Payload长度、Index或参数值错误 */
#define COMS_ACK_BUSY                0x04u /* MCU忙，暂不能受理 */
#define COMS_ACK_STATE_NOT_ALLOWED   0x05u /* 当前车辆/设备状态不允许执行 */
#define COMS_ACK_PERMISSION_DENIED   0x06u /* Index或CAN发送权限不允许 */

typedef enum {
    COMS_EVENT_EXECUTION_RESULT = 9, /* 0x8000 通用应答，沿用既有编号 */
    COMS_EVENT_CHARGER_FAULT = 10,   /* 0x0111，CAN Index 0x1E00 */
} coms_mcu_event_type_t;

#define COMS_CHARGER_FAULT_RAISED    0x02u /* EventCode：故障产生 */
#define COMS_CHARGER_FAULT_RECOVERED 0x03u /* EventCode：故障恢复 */

typedef enum {
    COMS_CAN_NOT_INITIALIZED = 0,
    COMS_CAN_INIT_OK = 1,
    COMS_CAN_INIT_FAILED = 2,
} coms_mcu_can_init_t;

typedef enum {
    COMS_CAN_BUS_NORMAL = 0,
    COMS_CAN_BUS_WARNING = 1,
    COMS_CAN_BUS_PASSIVE = 2,
    COMS_CAN_BUS_OFF = 3,
    COMS_CAN_BUS_RX_TIMEOUT = 4,
} coms_mcu_can_bus_t;

typedef enum {
    COMS_EEPROM_READ = 0x01,
    COMS_EEPROM_WRITE = 0x02,
} coms_mcu_eeprom_operation_t;

typedef enum {
    COMS_EEPROM_AUTO_LOCK_MINUTES = 0x01, /* 默认3分钟，未规定额外范围 */
    COMS_EEPROM_POWER_SOUND = 0x02, /* 0关闭，1开启 */
    COMS_EEPROM_RATED_VOLTAGE = 0x03, /* 0.1V，例如480=48.0V */
    COMS_EEPROM_UNIT_SYSTEM = 0x04, /* 0公制，1英制 */
} coms_mcu_eeprom_key_t;

/* 通用应答的执行结果，不等于0x0016配置回显或CAN状态结果。
 * 原Seq属于SoC发送端，不使用应答帧自身Seq匹配原请求。 */
typedef struct {
    uint16_t original_msg_id;
    uint16_t original_seq;
    uint8_t result; /* COMS_ACK_*：0x00成功，0x01～0x06为不同失败原因 */
} coms_mcu_execution_result_t;

typedef enum {
    COMS_SECURITY_ARM = 1,
    COMS_SECURITY_DISARM = 2,
    COMS_SECURITY_FIND_START = 3,
    COMS_SECURITY_FIND_STOP = 4,
} coms_mcu_security_operation_t;

typedef enum {
    COMS_DRIVE_MODE_ECO = 0,
    COMS_DRIVE_MODE_SPORT = 1,
    COMS_DRIVE_MODE_NORMAL = 2,
} coms_mcu_drive_mode_t;

typedef enum {
    COMS_QUERY_MODULE_VERSION = 0x01,
    COMS_QUERY_ICCID = 0x02,
    COMS_QUERY_IMEI = 0x03,
} coms_mcu_query_type_t;

/* 0x0111 充电器故障事件（CAN Index 0x1E00），保留协议原值。 */
typedef struct {
    uint8_t fault_code; /* Data 中的 U8 ChargerFault 故障码 */
    uint8_t event_code; /* COMS_CHARGER_FAULT_RAISED / COMS_CHARGER_FAULT_RECOVERED */
    uint8_t severity;   /* 0 信息，1 警告，2 严重，0xFF 未知 */
} coms_mcu_charger_fault_t;

typedef struct {
    coms_mcu_event_type_t type;
    union {
        coms_mcu_execution_result_t execution_result;
        coms_mcu_charger_fault_t charger_fault;
    } data;
} coms_mcu_event_t;

/* 通知 0x8000 通用应答和 0x0111 充电器故障；按 type 读取对应的 data 成员。
 * parse 线程同步调用，event 仅在回调期间有效。单订阅者，NULL 注销；禁止阻塞或直接操作 UI。 */
typedef void (*coms_mcu_event_cb_t)(const coms_mcu_event_t* event);

/* 返回当前可信 UTC 秒；未同步/获取失败返回0。
 * 可从多个发送线程调用，必须线程安全、不阻塞且不得重入发送接口；
 * 函数须在模块使用期间有效。 */
typedef uint32_t (*coms_mcu_timestamp_provider_t)(void);

#if MW_MCU_COM_ENABLE


/* ---- 生命周期(传输由 MW_MCU_COM_TRANSPORT 编译期确定) ---- */
int coms_mcu_init(void);
int coms_mcu_deinit(void);
int coms_mcu_is_started(void);

/* ---- 通用应答与充电器故障订阅 ---- */
int coms_mcu_set_event_cb(coms_mcu_event_cb_t cb);
/* NULL 注销；未注册时所有发送帧 Timestamp=0，可在 init 前注册。 */
int coms_mcu_set_timestamp_provider(coms_mcu_timestamp_provider_t provider);

/* datalen 仅为 Payload 长度；发送时清除Flags预留位，Seq 自动循环递增（0..65535）。
 * 返回0表示成功入队，非底层发送完成；普通业务接口 Flags=0，不请求MCU应答。
 * UART对带ACK_REQ的帧自动应答；握手用0x8001，在线心跳及其他请求用0x8000。
 * 通用应答不再触发应答；不提供自动去重或超时重发。
 * 此接口分配新Seq，不用于重发；重发编码须保留原MsgID/Seq。 */
int coms_mcu_send(uint16_t msg_id, uint8_t flags, const uint8_t* payload,
                  uint16_t datalen);

/* 空Payload、Flags=0发送0x801A，返回0仅表示入队成功。
 * MCU主动上报和查询结果均更新 VEH_MCU_CAN_*；相同值不触发变更回调。
 * 0x8000执行确认不能代替0x001A状态结果。 */
int coms_send_request_can_status(void);

/* Flags=0；返回0仅代表请求入队，0x0016回显更新 VEH_MCU_EEPROM_*。
 * 写执行成功须看COMS_EVENT_EXECUTION_RESULT；MCU负责持久化及读回校验。
 * 电压按大端U16编码，其余Key为U8。 */
int coms_send_eeprom_read(coms_mcu_eeprom_key_t key);
int coms_send_eeprom_write(coms_mcu_eeprom_key_t key, uint16_t value);

/* Flags=0；返回0仅代表入队，执行结果经COMS_EVENT_EXECUTION_RESULT通知。 */
int coms_send_power_control(uint8_t power_on);
/* 0x800A: Operation(1..4) + Reserved(固定为0)。 */
int coms_send_security_control(coms_mcu_security_operation_t operation);

/* 0x800D: TotalGear(1..15), DriveMode(0..2), ECU原始档位编码, Headlight(0/1)。
 * target_gear 原样编码，不按档位总数校验。 */
int coms_send_vehicle_control(uint8_t total_gear, coms_mcu_drive_mode_t drive_mode,
                              uint8_t target_gear, uint8_t headlight_on);

/* 请求仅携带QueryType；0x0017更新 VEH_MCU_MODULE_INFO_* 元数据，文本不入库。
 * 查询失败经通用执行结果事件通知。 */
int coms_send_query_module_info(coms_mcu_query_type_t query_type);

/* 以下四个接口发送 0x800E（Flags=0），由 MCU 将仪表数据项下发至 CAN。
 * 参数传协议整数值，不在接口内换算单位；0 仅表示入队成功，-1 表示参数越界或入队失败。 */

/** @brief 0x3300：下发仪表人力功率。
 *  @param human_power_w 0x01，人力功率，U16，1 W。 */
int coms_send_instrument_human_power(uint16_t human_power_w);

/** @brief 0x3301：下发仪表时间信息。
 *  @param total_ride_minutes 0x01，骑行总时间，U32，1 min。
 *  @param max_shutdown_minutes 0x02，最大关机时间，U8，1 min。 */
int coms_send_instrument_time(uint32_t total_ride_minutes, uint8_t max_shutdown_minutes);

/** @brief 0x3302：下发仪表里程和最高速度。
 *  @param total_mileage_km 0x01，总里程，U24，1 km，范围 0～0xFFFFFF。
 *  @param trip_mileage_deci_km 0x02，单次里程，U24，0.1 km，范围 0～0xFFFFFF。
 *  @param max_speed_deci_kmh 0x03，最高速度，U16，0.1 km/h。 */
int coms_send_instrument_mileage_speed(uint32_t total_mileage_km, uint32_t trip_mileage_deci_km,
                                       uint16_t max_speed_deci_kmh);

/** @brief 0x3303：下发仪表平均速度和维护里程。
 *  @param average_speed_deci_kmh 0x01，平均速度，U16，0.1 km/h。
 *  @param maintenance_mileage_deci_km 0x02，维护里程，U24，0.1 km，范围 0～0xFFFF。 */
int coms_send_instrument_speed_maintenance(uint16_t average_speed_deci_kmh,
                                          uint32_t maintenance_mileage_deci_km);

/* UART握手成功应答已入队；不因心跳中断自动清除。 */
bool coms_mcu_get_handshake_state(void);
#if MW_MCU_COM_TRANSPORT == 0
/* 最近一次握手或心跳成功应答入队时的单调毫秒计数；尚未握手或停止后为0。 */
uint64_t coms_mcu_get_last_online_ms(void);
#endif

/* ---- 运行统计(coms_core.c 实现; 跨 init/deinit 累计, out=NULL 返回 -1) ---- */
int coms_mcu_get_stats(coms_mcu_stats_t* out);

#else /* MW_MCU_COM_ENABLE=0：空转内联桩，调用点无需 #if 包裹 */
static inline int coms_mcu_init(void) { return -1; }
static inline int coms_mcu_deinit(void) { return 0; }
static inline int coms_mcu_is_started(void) { return 0; }
static inline int coms_mcu_set_event_cb(coms_mcu_event_cb_t cb) { (void)cb; return -1; }
static inline int coms_mcu_set_timestamp_provider(coms_mcu_timestamp_provider_t p) { (void)p; return -1; }
static inline int coms_mcu_send(uint16_t id, uint8_t f, const uint8_t* p, uint16_t n) { (void)id;(void)f;(void)p;(void)n; return -1; }
static inline int coms_send_request_can_status(void) { return -1; }
static inline int coms_send_eeprom_read(coms_mcu_eeprom_key_t k) { (void)k; return -1; }
static inline int coms_send_eeprom_write(coms_mcu_eeprom_key_t k, uint16_t v) { (void)k;(void)v; return -1; }
static inline int coms_send_power_control(uint8_t p) { (void)p; return -1; }
static inline int coms_send_security_control(coms_mcu_security_operation_t op) { (void)op; return -1; }
static inline int coms_send_vehicle_control(uint8_t n, coms_mcu_drive_mode_t m, uint8_t g, uint8_t h) { (void)n;(void)m;(void)g;(void)h; return -1; }
static inline int coms_send_query_module_info(coms_mcu_query_type_t q) { (void)q; return -1; }
static inline int coms_send_instrument_human_power(uint16_t w) { (void)w; return -1; }
static inline int coms_send_instrument_time(uint32_t total, uint8_t max_shutdown) { (void)total; (void)max_shutdown; return -1; }
static inline int coms_send_instrument_mileage_speed(uint32_t total, uint32_t trip, uint16_t max_speed) { (void)total; (void)trip; (void)max_speed; return -1; }
static inline int coms_send_instrument_speed_maintenance(uint16_t speed, uint32_t maintenance) { (void)speed; (void)maintenance; return -1; }
static inline bool coms_mcu_get_handshake_state(void) { return false; }
#if MW_MCU_COM_TRANSPORT == 0
static inline uint64_t coms_mcu_get_last_online_ms(void) { return 0; }
#endif
static inline int coms_mcu_get_stats(coms_mcu_stats_t* out) { (void)out; return -1; }
#endif /* MW_MCU_COM_ENABLE */

#ifdef __cplusplus
}
#endif
#endif /* __COMS_MCU_H__ */
