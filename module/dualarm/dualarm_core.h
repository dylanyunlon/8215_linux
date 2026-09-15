#ifndef __DUALARM_CORE_H__
#define __DUALARM_CORE_H__

/**
 * @file dualarm_core.h
 * @brief ARM2 核间通信框架 -- 消息常量 + 池 + 收发入口(内部头)
 *
 * 消息布局对齐 drivers/misc/atc/drv_dual.h 的 BIM2 SINFO 寄存器消息:
 *   16B = 4×u32: header = module<<24 | dir<<16 | msg_id, 后跟 P2/P3/P4
 *   HWSendMessage 内部把 dir 置为 ARM1TOARM2(1); 接收侧 GETMESSAGEDIR 判方向。
 */
#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "dev_config.h"
#include "hal_dualarm.h"

#if MW_ARM2_COM_ENABLE

/* ---- module id(对齐 drv_dual.h) ---- */
#define DUALARM_MOD_AEC              0x0u
#define DUALARM_MOD_BCAR             0x1u
#define DUALARM_MOD_BOOTANIMATION    0x2u
#define DUALARM_MOD_ARM2SYSTEMSERVICE 0x3u

/* ---- 方向 ---- */
#define DUALARM_DIR_ARM1TOARM2 1u
#define DUALARM_DIR_ARM2TOARM1 2u

/* ---- header 编码(对齐 MSG_COMBINE) ---- */
#define DUALARM_MSG_COMBINE(module, msg_id) (((uint32_t)(module) << 24) | (uint32_t)(msg_id))
#define DUALARM_GET_MODULE(h)  (((uint32_t)(h) >> 24) & 0xFFu)
#define DUALARM_GET_DIR(h)     (((uint32_t)(h) >> 16) & 0xFFu)
#define DUALARM_GET_MSGID(h)   ((uint32_t)(h) & 0xFFFFu)

/* ---- arm2system_service 消息 id(对齐 arm2system_service.h 枚举) ---- */
#define DUALARM_MSG_HB             0u  /* HEARTBEAT (内核侧发, 中间件不发) */
#define DUALARM_MSG_KERNEL_PANIC   1u  /* (内核侧) */
#define DUALARM_MSG_HB_START       2u  /* HEARTBEAT_START */
#define DUALARM_MSG_REBOOT         3u
#define DUALARM_MSG_AWTK_START     4u
#define DUALARM_MSG_VSYNC          5u

/* rx 哨兵: 不收任何 group(默认, 8215E 无自由 group 时用) */
#define DUALARM_RX_MODULE_NONE 0xFFu

/* ---- 消息(静态池实体) ---- */
typedef struct {
    hal_dualarm_msg_t msg;
} dualarm_msg_t;

/* ---- 消息池 ---- */
dualarm_msg_t* dualarm_pool_alloc(void);
void dualarm_pool_free(dualarm_msg_t* msg);

/* ---- 发送入口(组消息并入 tx 队列) ---- */
int dualarm_send_frame(uint32_t module, uint32_t msg_id,
                       uint32_t p2, uint32_t p3, uint32_t p4);

/* ---- 当前传输句柄(诊断/自检用) ---- */
hal_dualarm_t* dualarm_transport_get(void);

/* ---- 解析分发(dualarm_parse.c 实现) ---- */
void dualarm_parse_dispatch(const hal_dualarm_msg_t* msg);

#endif /* MW_ARM2_COM_ENABLE */

#ifdef __cplusplus
}
#endif
#endif /* __DUALARM_CORE_H__ */
