/**
 * @brief dualarm_send.c -- ARM2 下发命令组帧(对齐 arm2system_service 消息 id)
 * 每条命令 = 组 header + dualarm_send_frame()。HWSendMessage 多写者安全,
 * 不与内核 ISR 冲突。注意: 心跳(HEARTBEAT)由内核 arm2system_service 300ms
 * kthread 承担, 本模块不重复发(避免双心跳); HEARTBEAT_START 仅供调试/自启场景。
 *
 * 注: shutdown 是 ARM2->SoC 方向(内核 arm2system_service 收到后 orderly_poweroff),
 *     SoC 不向 ARM2 发 shutdown, 故本模块无 send_shutdown。
 */
#include "dualarm_core.h"
#include "dualarm.h"

#if MW_ARM2_COM_ENABLE

int dualarm_send(uint32_t module, uint32_t msg_id,
                 uint32_t p2, uint32_t p3, uint32_t p4) {
    return dualarm_send_frame(module, msg_id, p2, p3, p4);
}

int dualarm_send_awtk_start(void) {
    /* AWTK_START 当前由 bootanidrv 代发(doc 设计债⑤); 迁入本模块后由此发出。
     * 迁移期两路径并存, 由调用方切流(避免双发)。 */
    return dualarm_send_frame(DUALARM_MOD_ARM2SYSTEMSERVICE,
                              DUALARM_MSG_AWTK_START, 0, 0, 0);
}

int dualarm_send_reboot(uint32_t event) {
    return dualarm_send_frame(DUALARM_MOD_ARM2SYSTEMSERVICE,
                              DUALARM_MSG_REBOOT, event, 0, 0);
}

int dualarm_send_heartbeat_start(void) {
    /* 调试用: 显式让 ARM2 启动心跳 kthread(正常由内核侧自动启动) */
    return dualarm_send_frame(DUALARM_MOD_ARM2SYSTEMSERVICE,
                              DUALARM_MSG_HB_START, 0, 0, 0);
}

#endif /* MW_ARM2_COM_ENABLE */
