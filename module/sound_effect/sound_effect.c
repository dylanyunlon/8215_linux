/**
 * @file sound_effect.c
 * @brief 场景音效引擎核心(module/sound_effect) -- 事件映射 + 优先级调度（占位）
 *
 * 由触发事件查表得到音效条目, 按"新事件优先级 >= 当前播放优先级"抢占,
 * 否则丢弃(低优先级不打断重要提示)。循环条目标记 loop 且受 loop_max 限制。
 * 实际播放交给宿主 sound_playback_cb(SDK 音频服务); 本模块不直接出声音。
 * 触发源(coms_parse 的状态变化 / 本地业务)适配 [TODO]。
 */
#include "sound_effect.h"
#include "mw_log.h"
#include "mw_lock.h"
#include "osal.h"
#include <string.h>

#if MW_SOUND_ENABLE

/* ---- 语义表: 12 提示 + 4 个性化 + 4 彩蛋 + 1 自定义 ----
 * 文件编号参考文档 §6(41/61/62/63/71/91/92/111/121/01-03/11-13/21-23/31-33),
 * 版本处境, 待客户交付后填实际路径。 */
const sound_map_t sound_maps[] = {
    /* 提示音 */
    { SEV_FIND_VEHICLE,      SOUND_PRIO_HIGH, 1, 1, "sfx_find_10s" , "一键寻车(循环)" },
    { SEV_READY,             SOUND_PRIO_HIGH, 0, 0, "sfx_ready"    , "上电Ready"       },
    { SEV_CHARGER_PLUG,      SOUND_PRIO_NORMAL,0,0, "sfx_chg_plug" , "充电器连接"       },
    { SEV_CHARGING_START,    SOUND_PRIO_NORMAL,0,0, "sfx_chg_start", "开始充电"         },
    { SEV_DRIVE_MODE_CHANGE, SOUND_PRIO_HIGH,  0,0, "sfx_mode"     , "驾驶模式切换"     },
    { SEV_TURN_LEFT,         SOUND_PRIO_CRIT,  0,0, "sfx_turn_l"   , "左转向"           },
    { SEV_TURN_RIGHT,        SOUND_PRIO_CRIT,  0,0, "sfx_turn_r"   , "右转向"           },
    { SEV_FAULT,             SOUND_PRIO_CRIT,  1, 0, "sfx_fault"    , "故障提示"         },
    { SEV_UNLOCK,            SOUND_PRIO_NORMAL,0,0, "sfx_unlock"   , "解锁"             },
    { SEV_LOCK,              SOUND_PRIO_NORMAL,0,0, "sfx_lock"     , "上锁"             },
    { SEV_BSD_ALARM,         SOUND_PRIO_CRIT,  1, 0, "sfx_bsd"      , "BSD报警(循环)"    },
    { SEV_LOW_BATTERY,       SOUND_PRIO_CRIT,  1, 0, "sfx_lowbat"   , "低电量(SOC≤10%)"  },
    { SEV_LOCK_COUNTDOWN,    SOUND_PRIO_HIGH,  1, 0, "sfx_countdown", "锁车倒计时"       },
    /* 个性化 */
    { SEV_BOOTING,           SOUND_PRIO_NORMAL,0,0, "sfx_boot"     , "开机"             },
    { SEV_SHUTDOWN,          SOUND_PRIO_NORMAL,0,0, "sfx_shutdown" , "关机"             },
    { SEV_HELLO,             SOUND_PRIO_LOW,   0,0, "sfx_hello"    , "Hello打招呼"      },
    { SEV_ALARM,             SOUND_PRIO_CRIT,  1, 10,"sfx_alarm"    , "报警(循环≤10s)"   },
    /* 彩蛋 */
    { SEV_FESTIVAL,          SOUND_PRIO_LOW,   0,0, "sfx_festival" , "节日"             },
    { SEV_ANNIVERSARY,       SOUND_PRIO_LOW,   0,0, "sfx_anni"     , "纪念日"           },
    { SEV_MILESTONE,         SOUND_PRIO_LOW,   0,0, "sfx_mile"     , "里程碑"           },
    { SEV_CHEAT,             SOUND_PRIO_LOW,   0,0, "sfx_cheat"    , "秘籍操作"         },
    /* 自定义 */
    { SEV_CUSTOM,            SOUND_PRIO_LOW,   0,0, "sfx_custom"   , "自定义音效"       },
};
const unsigned sound_maps_cnt = (unsigned)(sizeof(sound_maps) / sizeof(sound_maps[0]));

const sound_map_t* sound_map_find(sound_event_id_e ev) {
    for (unsigned i = 0; i < sound_maps_cnt; i++)
        if (sound_maps[i].event == ev) return &sound_maps[i];
    return NULL;
}

/* ---- 播放状态 ---- */
static osal_mutex_t g_lock = OSAL_MUTEX_INIT;
static const sound_map_t* s_active = NULL;
static int  s_loop_left = 0;
static sound_playback_cb_t s_cb = NULL;

static sound_effect_stats_t g_stats;
static osal_mutex_t g_stats_lock = OSAL_MUTEX_INIT;

int sound_effect_is_started(void) { return 1; }

int sound_effect_set_playback_cb(sound_playback_cb_t cb) {
    osal_mutex_lock(&g_lock);
    s_cb = cb;
    osal_mutex_unlock(&g_lock);
    return 0;
}

int sound_effect_active(sound_event_id_e* out_ev) {
    int has;
    osal_mutex_lock(&g_lock);
    has = (s_active != NULL);
    if (has && out_ev) *out_ev = s_active->event;
    osal_mutex_unlock(&g_lock);
    return has;
}

/** 调度决策(纯逻辑, 便于宿主测试):
 *  return 1=允许播放/抢占, 0=丢弃(低优先级不打断)。 */
static int schedule_allows(const sound_map_t* cur, const sound_map_t* nw) {
    if (!cur) return 1;              /* 空闲 */
    return nw->prio >= cur->prio;    /* >= 抢占, < 丢弃 */
}

int sound_effect_play(sound_event_id_e ev) {
    const sound_map_t* m = sound_map_find(ev);
    osal_mutex_lock(&g_stats_lock);
    g_stats.total_trigger++;
    osal_mutex_unlock(&g_stats_lock);
    if (!m) {
        osal_mutex_lock(&g_stats_lock);
        g_stats.lookup_miss++;
        osal_mutex_unlock(&g_stats_lock);
        mw_log_warn("[sound] unknown event %d\n", (int)ev);
        return -1;
    }
    osal_mutex_lock(&g_lock);
    if (!schedule_allows(s_active, m)) {
        osal_mutex_unlock(&g_lock);
        osal_mutex_lock(&g_stats_lock);
        g_stats.dropped++;
        osal_mutex_unlock(&g_stats_lock);
        mw_log_debug("[sound] drop %s(%d) by prio, current=%s\n",
                     m->file, m->prio, s_active ? s_active->file : "-");
        return 0;
    }
    s_active = m;
    s_loop_left = (m->loop ? (m->loop_max ? m->loop_max : -1) : 0);
    sound_playback_cb_t cb = s_cb;
    osal_mutex_unlock(&g_lock);

    osal_mutex_lock(&g_stats_lock);
    g_stats.played++;
    osal_mutex_unlock(&g_stats_lock);
    mw_log_info("[sound] play %s(%s) prio=%d loop=%s\n",
                m->file, m->note, m->prio,
                (m->loop ? "yes" : "no"));
    if (cb) cb(m, s_loop_left);      /* 宿主实际播放 */
    return 1;
}

int sound_effect_stop(sound_event_id_e ev) {
    osal_mutex_lock(&g_lock);
    if (s_active && (ev == SEV_MAX || s_active->event == ev)) {
        const sound_map_t* m = s_active;
        s_active = NULL;
        s_loop_left = 0;
        sound_playback_cb_t cb = s_cb;
        osal_mutex_unlock(&g_lock);
        if (cb) cb(m, 0);            /* loop_left=0 通知宿主停止 */
        mw_log_info("[sound] stop %s\n", m->file);
        return 1;
    }
    osal_mutex_unlock(&g_lock);
    return 0;
}

int sound_effect_get_stats(sound_effect_stats_t* out) {
    if (!out) return -1;
    osal_mutex_lock(&g_stats_lock);
    *out = g_stats;
    osal_mutex_unlock(&g_stats_lock);
    return 0;
}

int sound_effect_init(void) {
    osal_mutex_lock(&g_lock);
    s_active = NULL; s_loop_left = 0;
    osal_mutex_unlock(&g_lock);
    mw_log_info("[sound] init ok, %u maps\n", sound_maps_cnt);
    return 0;
}

int sound_effect_deinit(void) {
    osal_mutex_lock(&g_lock);
    s_active = NULL; s_loop_left = 0;
    osal_mutex_unlock(&g_lock);
    return 0;
}

#endif /* MW_SOUND_ENABLE */