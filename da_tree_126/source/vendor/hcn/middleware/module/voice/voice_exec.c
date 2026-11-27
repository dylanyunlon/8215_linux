/**
 * @file voice_exec.c
 * @brief 语音指令执行路由(module/voice) -- 按域分派（占位）
 *
 * 宿主把识别到的指令经 voice_exec_dispatch() 交给本层, 本层按 cmd->domain
 * 查已注册执行器并调用; 未注册打 no-handler(占位)。设计为纯路由, 不 include
 * 任何具体功能模块, host 可测。
 * [TODO] 各域接入: Media->bt/audio; 灯控->coms; 界面->AWTK; Vehicle->快照。
 */
#include "voice_exec.h"
#include "mw_log.h"
#include "osal.h"
#include "mw_lock.h"
#include <string.h>

#if MW_VOICE_ENABLE

typedef struct {
    const char*   domain;
    voice_exec_fn fn;
} voice_exec_entry_t;

static voice_exec_entry_t s_handlers[VOICE_EXEC_MAX_HANDLERS];
static int s_cnt = 0;
static osal_mutex_t g_lock = OSAL_MUTEX_INIT;

void voice_exec_reset(void) {
    osal_mutex_lock(&g_lock);
    s_cnt = 0;
    osal_mutex_unlock(&g_lock);
}

int voice_exec_register(const char* domain, voice_exec_fn fn) {
    if (!domain || !domain[0] || !fn) return -1;
    osal_mutex_lock(&g_lock);
    for (int i = 0; i < s_cnt; i++) {
        if (strcmp(s_handlers[i].domain, domain) == 0) {
            s_handlers[i].fn = fn;
            osal_mutex_unlock(&g_lock);           /* 覆盖 */
            return 0;
        }
    }
    if (s_cnt >= VOICE_EXEC_MAX_HANDLERS) { osal_mutex_unlock(&g_lock); return -1; }
    s_handlers[s_cnt].domain = domain;
    s_handlers[s_cnt].fn = fn;
    s_cnt++;
    osal_mutex_unlock(&g_lock);
    return 0;
}

void voice_exec_dispatch(const voice_cmd_t* cmd, const char* raw) {
    if (!cmd) return;
    voice_exec_fn fn = NULL;
    osal_mutex_lock(&g_lock);
    for (int i = 0; i < s_cnt; i++) {
        if (strcmp(s_handlers[i].domain, cmd->domain) == 0) {
            fn = s_handlers[i].fn;
            break;
        }
    }
    osal_mutex_unlock(&g_lock);
    if (fn) { fn(cmd); return; }
    mw_log_info("[voice-exec] no handler for domain='%s' id='%s'%s%s\n",
                cmd->domain, cmd->id, raw ? " raw=" : "", raw ? raw : "");
}

#endif /* MW_VOICE_ENABLE */