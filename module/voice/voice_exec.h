#ifndef __VOICE_EXEC_H__
#define __VOICE_EXEC_H__

/**
 * @file voice_exec.h
 * @brief 语音指令执行路由(module/voice) -- 占位
 *
 * 把 voice 识别到的指令按 功能域 分派到"执行器"。执行器由宿主按域注入
 * (voice_exec_register), 所以本层只做路由不碰具体模块, 保持分层:
 *   voice(event_cb) -> 宿主调 voice_exec_dispatch(cmd) -> 按域找注入 handler
 *
 * 未登记的域默认打到 no-handler 日志(占位)。将来各域接:
 *   Media -> bt/audio_service(A2DP 待客户 BT 库); 灯控 -> coms_send_light_ctrl
 *   界面 -> AWTK 页面切换; Vehicle 查询 -> vehicle_param 快照 等。
 */
#ifdef __cplusplus
extern "C" {
#endif

#include "voice_cmd.h"

#if MW_VOICE_ENABLE

#define VOICE_EXEC_MAX_HANDLERS 12

/** 单域执行器(对识别到的该域指令执行; 须秒返) */
typedef void (*voice_exec_fn)(const voice_cmd_t* cmd);

/* ---- 注册一个域的执行器(domain 为 VOICE_DOMAIN_*; 重复注册覆盖) ---- */
int voice_exec_register(const char* domain, voice_exec_fn fn);

/** 清空已注册执行器。 */
void voice_exec_reset(void);

/** 按 cmd->domain 分派到已注册执行器; 无则打印 no-handler。
 *  供宿主在 voice event_cb 内调用: cb(cmd,raw){ voice_exec_dispatch(cmd,raw); } */
void voice_exec_dispatch(const voice_cmd_t* cmd, const char* raw);

#else /* MW_VOICE_ENABLE=0 */
typedef void (*voice_exec_fn)(const voice_cmd_t* cmd);
static inline int  voice_exec_register(const char* d, voice_exec_fn f){(void)d;(void)f;return -1;}
static inline void voice_exec_reset(void){}
static inline void voice_exec_dispatch(const voice_cmd_t* c, const char* r){(void)c;(void)r;}
#endif /* MW_VOICE_ENABLE */

#ifdef __cplusplus
}
#endif
#endif /* __VOICE_EXEC_H__ */