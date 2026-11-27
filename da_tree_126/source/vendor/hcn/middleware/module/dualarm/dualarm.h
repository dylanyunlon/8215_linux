#ifndef __DUALARM_H__
#define __DUALARM_H__

/**
 * @file dualarm.h
 * @brief ARM2 核间通信模块(module/dualarm) -- 公开 API
 *
 * 经 /dev/dualarm-dev 与 ARM2(FreeRTOS 辅核) 收发 16B 寄存器消息
 * (BIM2 SINFO + TOCORISC 中断底座)。总开关 MW_ARM2_COM_ENABLE。
 *
 * 定位(路线甲 P0):
 *   - send 全通: SoC→ARM2 下发命令(awtk_start/shutdown/reboot/自定义),
 *     HWSendMessage 多写者安全, 不与内核 ISR 冲突;
 *   - receive 框架就绪但默认空闲: HWGetMessage 单消费者语义, 8215E 上
 *     所有可收 group(AEC/BOOTANIMATION/ARM2SYSTEMSERVICE) 均被内核 ISR
 *     占用(bootanidrv/arm2system_service)。故 MW_ARM2_COM_RX_MODULE 默认
 *     0xFF(不收), 待 P1 arm2com 内核驱动收拢 group 路由后给出自由 group
 *     再填实值。rx 线程在哨兵模式下只刷新 tick 维持 selfcheck, 不调 recv。
 *   - 不接管 panic/shutdown/心跳/resume-拉起: 这些留内核(arm2system_service
 *     300ms kthread、orderly_poweroff、ARM2 复位)。本模块只做控制面收发门面。
 *
 * 数据链路: 上层(vehicle_services)经 vs_arm2_* 门面调用, 不直接 include
 * <mw/dualarm.h>。未登记命令经 dualarm_set_event_cb() 抛给宿主。
 */
#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "dev_config.h"

/* ---- 运行统计(启用/禁用两分支共用类型) ---- */
typedef struct {
    uint32_t frames_ok;  /* 收到并进入接收队列的消息数 */
    uint32_t rx_drop;    /* 接收队列满导致丢消息 */
    uint32_t tx_drop;    /* 发送队列入队失败 */
    uint32_t tx_fail;    /* 底层发送失败(ioctl 错) */
    uint32_t pool_empty; /* 消息池耗尽导致丢 */
} dualarm_stats_t;

#if MW_ARM2_COM_ENABLE

/**
 * 收到整条 16B 消息的事件回调。
 *
 * 契约:
 *  - 在 parse 线程上下文同步执行, 必须秒返(只存值/转发), 禁止阻塞/UI 操作;
 *  - payload 即 hal_dualarm_msg_t 指针, 仅回调返回前有效, 需保留请拷贝;
 *  - 回调内允许调 dualarm_send_*(tx 队列独立, 不会自锁)。
 */
typedef void (*dualarm_event_cb_t)(uint32_t module, uint32_t msg_id,
                                   uint32_t p2, uint32_t p3, uint32_t p4);

/* ---- 生命周期 ---- */
int dualarm_init(void);
int dualarm_deinit(void);
int dualarm_is_started(void);

/* ---- 事件订阅 ---- */
int dualarm_set_event_cb(dualarm_event_cb_t cb);

/* ---- 下发命令(返回 0 成功) ---- */
int dualarm_send(uint32_t module, uint32_t msg_id,
                 uint32_t p2, uint32_t p3, uint32_t p4);
int dualarm_send_awtk_start(void);
int dualarm_send_reboot(uint32_t event);
int dualarm_send_heartbeat_start(void);

/* ---- 运行统计(跨 init/deinit 累计, out=NULL 返回 -1) ---- */
int dualarm_get_stats(dualarm_stats_t* out);

#else /* MW_ARM2_COM_ENABLE=0: 空转内联桩, 调用点无需 #if 包裹 */
typedef void (*dualarm_event_cb_t)(uint32_t module, uint32_t msg_id,
                                   uint32_t p2, uint32_t p3, uint32_t p4);
static inline int dualarm_init(void) { return -1; }
static inline int dualarm_deinit(void) { return 0; }
static inline int dualarm_is_started(void) { return 0; }
static inline int dualarm_set_event_cb(dualarm_event_cb_t cb) { (void)cb; return -1; }
static inline int dualarm_send(uint32_t m, uint32_t id, uint32_t p2, uint32_t p3, uint32_t p4) {
    (void)m;(void)id;(void)p2;(void)p3;(void)p4; return -1;
}
static inline int dualarm_send_awtk_start(void) { return -1; }
static inline int dualarm_send_reboot(uint32_t e) { (void)e; return -1; }
static inline int dualarm_send_heartbeat_start(void) { return -1; }
static inline int dualarm_get_stats(dualarm_stats_t* out) { (void)out; return -1; }
#endif /* MW_ARM2_COM_ENABLE */

#ifdef __cplusplus
}
#endif
#endif /* __DUALARM_H__ */
