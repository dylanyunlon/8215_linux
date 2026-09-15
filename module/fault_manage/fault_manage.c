/**
 * @file fault_manage.c
 * @brief 故障管理模块核心(module/fault_manage) -- 活跃故障表 + 分级（占位）
 *
 * fault_manage_report() 登记/升级故障(静态表, 按 code 去重), 分级决定
 * 响应: 一级(红)发 CRIT 通知+故障音效, 二级(黄)发 HIGH 通知。联动
 * notify/sound_effect 均在各自 ENABLE=0 时空桩, 编译安全; 启用后自动生效。
 * 数据接入点 coms_parse 故障命令处——调整适配 [TODO]。
 */
#include "fault_manage.h"
#include "notify.h"
#include "sound_effect.h"
#include "mw_log.h"
#include "mw_lock.h"
#include "osal.h"

#if MW_FAULT_MANAGE_ENABLE

static fault_record_t s_faults[FAULT_MAX];
static int            s_cnt = 0;
static osal_mutex_t   g_lock = OSAL_MUTEX_INIT;

int fault_manage_is_started(void) { return 1; }

int fault_manage_active_count(void) {
    int c;
    osal_mutex_lock(&g_lock); c = s_cnt; osal_mutex_unlock(&g_lock);
    return c;
}

int fault_manage_query(fault_record_t* out, int max_out) {
    if (!out) return 0;
    osal_mutex_lock(&g_lock);
    int n = s_cnt < max_out ? s_cnt : max_out;
    for (int i = 0; i < n; i++) out[i] = s_faults[i];
    osal_mutex_unlock(&g_lock);
    return n;
}

static int idx_of(uint16_t code) {
    for (int i = 0; i < s_cnt; i++) if (s_faults[i].code == code) return i;
    return -1;
}

int fault_manage_clear(uint16_t code) {
    osal_mutex_lock(&g_lock);
    int i = idx_of(code);
    if (i < 0) { osal_mutex_unlock(&g_lock); return 0; }
    for (int j = i; j < s_cnt - 1; j++) s_faults[j] = s_faults[j + 1];
    s_cnt--;
    int cnt = s_cnt;
    osal_mutex_unlock(&g_lock);
    mw_log_info("[fault] clear code=0x%04X, %d active\n", code, cnt);
    return 1;
}

int fault_manage_clear_all(void) {
    osal_mutex_lock(&g_lock); s_cnt = 0; osal_mutex_unlock(&g_lock);
    mw_log_info("[fault] clear all\n");
    return 0;
}

int fault_manage_has_level(fault_level_e min_level) {
    if (min_level >= FAULT_LEVEL_MAX) min_level = FAULT_LEVEL_2;
    osal_mutex_lock(&g_lock);
    int has = 0;
    for (int i = 0; i < s_cnt; i++)
        if (s_faults[i].level >= min_level) { has = 1; break; }
    osal_mutex_unlock(&g_lock);
    return has;
}

/** 联动: 分级决定通知/音效严重度 */
static void link_fault(fault_level_e level) {
    notify_prio_e np = (level >= FAULT_LEVEL_1) ? NOTIFY_PRIO_CRIT : NOTIFY_PRIO_HIGH;
    notify_post(NOTIFY_SRC_FUNC, np, "车辆故障", MW_NOTIFY_TTL_MS_DEFAULT);
    sound_effect_play(SEV_FAULT);          /* 故障提示音(占位) */
}

int fault_manage_report(uint16_t code, fault_level_e level) {
    if (code == 0) return -1;
    if (level >= FAULT_LEVEL_MAX) level = FAULT_LEVEL_2;
    osal_mutex_lock(&g_lock);
    int i = idx_of(code);
    /* 升级: 已存在但更严重则覆盖; 新故障登记 */
    if (i >= 0) {
        if (s_faults[i].level < level) s_faults[i].level = level;
    } else {
        if (s_cnt >= FAULT_MAX) {          /* 表满: 丢弃新故障(占位, 可换策略) */
            osal_mutex_unlock(&g_lock);
            mw_log_warn("[fault] table full, drop code=0x%04X\n", code);
            return -2;
        }
        s_faults[s_cnt].code = code;
        s_faults[s_cnt].level = level;
        s_faults[s_cnt].ts_ms = (uint32_t)osal_tick_ms();
        s_cnt++;
    }
    int cnt = s_cnt;
    osal_mutex_unlock(&g_lock);

    mw_log_info("[fault] report code=0x%04X lvl=%d (%d active)\n",
                code, (int)level, cnt);
    link_fault(level);
    return 0;
}

int fault_manage_init(void) {
    osal_mutex_lock(&g_lock); s_cnt = 0; osal_mutex_unlock(&g_lock);
    mw_log_info("[fault] init ok, max=%d\n", (int)FAULT_MAX);
    return 0;
}

int fault_manage_deinit(void) {
    osal_mutex_lock(&g_lock); s_cnt = 0; osal_mutex_unlock(&g_lock);
    return 0;
}

#endif /* MW_FAULT_MANAGE_ENABLE */