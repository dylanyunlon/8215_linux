/**
 * @file dualarm_parse.c
 * @brief ARM2->SoC 上报消息解析分发(P0 骨架)
 *
 * 每条 16B 消息经 dualarm_parse_dispatch() 分发。P0 阶段只做:
 *  - 按方向过滤(只处理 ARM2TOARM1);
 *  - 未登记的具体语义命令就地日志(P1 再接 vehicle_param/事件契约);
 *  - 一律转发给订阅者(事件钩子 dualarm_set_event_cb)。
 *
 * 注: P0 默认 rx_module=0xFF(不收), 本文件不会被实际触发, 仅为 P1 预留骨架。
 */
#include "dualarm_core.h"
#include "dualarm.h"
#include "mw_log.h"
#include "mw_lock.h"

#if MW_ARM2_COM_ENABLE

static osal_mutex_t g_cb_lock = OSAL_MUTEX_INIT;
static dualarm_event_cb_t s_event_cb = NULL;

int dualarm_set_event_cb(dualarm_event_cb_t cb) {
    MW_MUTEX_GUARD(&g_cb_lock);
    s_event_cb = cb;
    return 0;
}

static void dispatch_event(uint32_t module, uint32_t msg_id,
                           uint32_t p2, uint32_t p3, uint32_t p4) {
    dualarm_event_cb_t cb;
    { MW_MUTEX_GUARD(&g_cb_lock); cb = s_event_cb; }
    if (cb) cb(module, msg_id, p2, p3, p4);
}

void dualarm_parse_dispatch(const hal_dualarm_msg_t* msg) {
    if (!msg) return;
    uint32_t dir = DUALARM_GET_DIR(msg->header);
    uint32_t module = DUALARM_GET_MODULE(msg->header);
    uint32_t msg_id = DUALARM_GET_MSGID(msg->header);

    if (dir != DUALARM_DIR_ARM2TOARM1) {
        return; /* 只处理 ARM2->ARM1 方向(含回环自测帧) */
    }

    mw_log_info("[dualarm] recv mod=0x%02x id=%u p2=%u p3=%u p4=%u\n",
                (unsigned)module, (unsigned)msg_id,
                (unsigned)msg->p2, (unsigned)msg->p3, (unsigned)msg->p4);

    /* P1 接入点: 此处按 module/msg_id 发布 vehicle_param(VEH_*) 或
     * 调具体语义处理器。P0 仅事件转发。 */
    dispatch_event(module, msg_id, msg->p2, msg->p3, msg->p4);
}

#endif /* MW_ARM2_COM_ENABLE */
