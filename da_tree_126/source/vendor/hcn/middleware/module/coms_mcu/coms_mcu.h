#ifndef __COMS_MCU_H__
#define __COMS_MCU_H__

/**
 * @file coms_mcu.h
 * @brief MCU 通信模块(module/coms_mcu) -- 公开 API
 *
 * 与仪表 MCU 的通信框架(恒晨 $$ 帧/BCC 协议)。总开关 MW_MCU_COM_ENABLE,
 * 传输编译期经 MW_MCU_COM_TRANSPORT 选定(0=UART 1=SPI, 参数组随传输关联)：
 *   UART: 从机主动流式上报, rx 线程滑窗组帧; 周期握手心跳(0x8000)。
 *   SPI : 板=主机/MCU=从机(GD32L235RBT6, MODE0)。从机拉低门铃 GPIO ->
 *         主机发通用请求帧(cmd 0x4000) -> transact 定长收帧; 单次最多
 *         4 帧(payload<=1024B), 帧头 bit7=还有数据。无自主心跳, 首个
 *         有效帧判活。设备/GPIO 为占位值, 调试板阶段校对(dev_config.h)。
 * 数据链路(P0 已接宿主): MCU 上报 -> coms_parse 发布 vehicle_param(VEH_* id)
 * -> UI 经门面订阅刷新; 控制型命令就地消费; 未登记命令经
 * coms_mcu_set_event_cb() 事件订阅抛给宿主。状态上报命令 COMS_CMD_RPT_*
 * 的 cmd 码为占位值, 待恒晨协议校对(见 coms_core.h)。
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

#if MW_MCU_COM_ENABLE

/**
 * 收到整帧的事件回调。cmd=命令字, payload/len=数据段(不含头尾CRC)。
 *
 * 契约:
 *  - 在 parse 线程上下文同步执行, 必须秒返: 只做存值/置脏/转发消息,
 *    禁止阻塞、UI 操作或长计算(会拖垮整条接收流水线);
 *  - payload 指向帧缓冲内部, 仅回调返回前有效, 需保留请自行拷贝;
 *  - 回调内允许调 coms_send_*(tx 队列独立, 不会自锁), 但会与解析
 *    顺序耦合, 不建议;
 *  - cmd=COMS_CMD_ACK_SHAKE_HANDS 由框架内部消费, 不经此回调派发。
 */
typedef void (*coms_mcu_event_cb_t)(uint16_t cmd, const uint8_t* payload,
                                    uint16_t len);

/* ---- 生命周期(传输由 MW_MCU_COM_TRANSPORT 编译期确定) ---- */
int coms_mcu_init(void);
int coms_mcu_deinit(void);
int coms_mcu_is_started(void);

/* ---- 事件订阅（解析骨架对外出口）---- */
int coms_mcu_set_event_cb(coms_mcu_event_cb_t cb);

/* ---- 下发命令（coms_send.c 实现，返回 0 成功）---- */
int coms_send_heartbeat(void);
int coms_send_req_version(void);
int coms_send_checkself(uint8_t state);
int coms_send_shutdown(void);
int coms_send_ctrl_system_mode(uint8_t abs_mode, uint8_t tcs_mode,
                               uint8_t trip_type);
int coms_send_set_time(uint16_t year, uint8_t mon, uint8_t day,
                       uint8_t hour, uint8_t min, uint8_t sec);
int coms_send_set_odo(uint32_t odo);
int coms_send_request_odo(void);
int coms_send_set_trip_a(uint32_t trip_a);
int coms_send_set_trip_b(uint32_t trip_b);
int coms_send_request_trip(uint8_t type);
int coms_send_clear_mileage(uint8_t type);
int coms_send_clear_eeprom(void);

/* ---- 占位下发命令(cmd 码占位, 待恒晨协议校对; 见 coms_core.h) ---- */
int coms_send_set_gear(uint8_t gear);
int coms_send_set_drive_mode(uint8_t mode);
int coms_send_light_ctrl(uint8_t light_id, uint8_t on_off);
int coms_send_find_vehicle(void);
int coms_send_password_result(uint8_t ok);

/* ---- 解析状态 getter（coms_parse.c 实现）---- */
bool coms_mcu_get_handshake_state(void);
bool coms_mcu_get_ign_state(void);
uint8_t coms_mcu_get_status(void);
const char* coms_mcu_get_version(void);

/* ---- 运行统计(coms_core.c 实现; 跨 init/deinit 累计, out=NULL 返回 -1) ---- */
int coms_mcu_get_stats(coms_mcu_stats_t* out);

#else /* MW_MCU_COM_ENABLE=0：空转内联桩，调用点无需 #if 包裹 */
typedef void (*coms_mcu_event_cb_t)(int cmd, const void* payload, int len);
static inline int coms_mcu_init(void) { return -1; }
static inline int coms_mcu_deinit(void) { return 0; }
static inline int coms_mcu_is_started(void) { return 0; }
static inline int coms_mcu_set_event_cb(coms_mcu_event_cb_t cb) { (void)cb; return -1; }
static inline int coms_send_heartbeat(void) { return -1; }
static inline int coms_send_req_version(void) { return -1; }
static inline int coms_send_checkself(uint8_t s) { (void)s; return -1; }
static inline int coms_send_shutdown(void) { return -1; }
static inline int coms_send_ctrl_system_mode(uint8_t a, uint8_t t, uint8_t tr) { (void)a;(void)t;(void)tr; return -1; }
static inline int coms_send_set_time(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi, uint8_t se) { (void)y;(void)mo;(void)d;(void)h;(void)mi;(void)se; return -1; }
static inline int coms_send_set_odo(uint32_t o) { (void)o; return -1; }
static inline int coms_send_request_odo(void) { return -1; }
static inline int coms_send_set_trip_a(uint32_t t) { (void)t; return -1; }
static inline int coms_send_set_trip_b(uint32_t t) { (void)t; return -1; }
static inline int coms_send_request_trip(uint8_t ty) { (void)ty; return -1; }
static inline int coms_send_clear_mileage(uint8_t ty) { (void)ty; return -1; }
static inline int coms_send_clear_eeprom(void) { return -1; }
static inline int coms_send_set_gear(uint8_t g) { (void)g; return -1; }
static inline int coms_send_set_drive_mode(uint8_t m) { (void)m; return -1; }
static inline int coms_send_light_ctrl(uint8_t id, uint8_t on) { (void)id;(void)on; return -1; }
static inline int coms_send_find_vehicle(void) { return -1; }
static inline int coms_send_password_result(uint8_t ok) { (void)ok; return -1; }
static inline bool coms_mcu_get_handshake_state(void) { return false; }
static inline bool coms_mcu_get_ign_state(void) { return false; }
static inline uint8_t coms_mcu_get_status(void) { return 0; }
static inline const char* coms_mcu_get_version(void) { return ""; }
static inline int coms_mcu_get_stats(coms_mcu_stats_t* out) { (void)out; return -1; }
#endif /* MW_MCU_COM_ENABLE */

#ifdef __cplusplus
}
#endif
#endif /* __COMS_MCU_H__ */