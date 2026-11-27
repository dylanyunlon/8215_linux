#ifndef __SOUND_EFFECT_H__
#define __SOUND_EFFECT_H__

/**
 * @file sound_effect.h
 * @brief 场景音效引擎(module/sound_effect) -- 公开 API（占位框架）
 *
 * 定位: 由各触发事件(MCU 状态变化/本地业务)驱动播放本地音效文件。
 * 本文档《产品功能清单SoC端分析与中间件实现规划》P1#5: 提示音效12项+
 * 个性化4项+彩蛋+自定义; 逻辑含 事件→音效文件映射(可配)、播放优先级与
 * 打断策略(参考光效 P0>P1…)、本地文件管理(默认+自定义+备份回滚)。
 *
 * 占位约定(本阶段):
 *   - 本模块只做 事件→文件映射 + 优先级调度(可 host 验证) 骨架;
 *   - 实际播放交给宿主 playback_cb(SDK 音频服务), 本模块不直接播;
 *   - 文件路径/编号为占位, 资源待客户交付(见文档 §6)。
 */
#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "dev_config.h"

/* ---- 音效事件(触发点语义) ---- */
typedef enum {
    /* --- 提示音效(12) --- */
    SEV_FIND_VEHICLE,       /* 一键寻车(10s 循环)     */
    SEV_READY,              /* 上电 Ready             */
    SEV_CHARGER_PLUG,       /* 充电器连接             */
    SEV_CHARGING_START,     /* 开始充电               */
    SEV_DRIVE_MODE_CHANGE,  /* 驾驶模式切换           */
    SEV_TURN_LEFT,          /* 左转向                 */
    SEV_TURN_RIGHT,         /* 右转向                 */
    SEV_FAULT,              /* 故障提示               */
    SEV_UNLOCK,             /* 解锁                   */
    SEV_LOCK,               /* 上锁                   */
    SEV_BSD_ALARM,          /* BSD 报警(循环至信号消失) */
    SEV_LOW_BATTERY,        /* 低电量(SOC≤10%)        */
    SEV_LOCK_COUNTDOWN,     /* 锁车倒计时(1s 一次)    */
    /* --- 个性化音效(4) --- */
    SEV_BOOTING,            /* 开机(3+1 可选)         */
    SEV_SHUTDOWN,           /* 关机(3+1)              */
    SEV_HELLO,              /* Hello 打招呼(3+1)      */
    SEV_ALARM,              /* 报警(3+1 循环≤10s)     */
    /* --- 彩蛋(4) --- */
    SEV_FESTIVAL,           /* 节日                   */
    SEV_ANNIVERSARY,        /* 纪念日                 */
    SEV_MILESTONE,          /* 里程碑                 */
    SEV_CHEAT,              /* 秘籍操作               */
    /* --- 自定义 --- */
    SEV_CUSTOM,             /* 自定义(BLE/WiFi 替换)  */
    SEV_MAX
} sound_event_id_e;

/* ---- 播放优先级(值越大越先/越可打断别人) ---- */
typedef enum {
    SOUND_PRIO_LOW = 0,     /* 个性化/彩蛋/自定义      */
    SOUND_PRIO_NORMAL,      /* 一般提示(充电/转向/解锁) */
    SOUND_PRIO_HIGH,        /* Ready/驾驶模式/寻车/倒计时 */
    SOUND_PRIO_CRIT,        /* 故障/报警/BSD/低电量    */
    SOUND_PRIO_MAX
} sound_prio_e;

/* ---- 运行统计 ---- */
typedef struct {
    uint32_t total_trigger;  /* 触发次数(含被忽略)   */
    uint32_t played;         /* 实际进入播放          */
    uint32_t dropped;        /* 被低优先级打断策略丢弃 */
    uint32_t lookup_miss;    /* 未知事件             */
} sound_effect_stats_t;

#if MW_SOUND_ENABLE

/** 单条音效条目(静态表 + 可被映射覆盖) */
typedef struct sound_map {
    sound_event_id_e event;   /* 触发事件            */
    sound_prio_e     prio;    /* 播放优先级          */
    uint8_t          loop;    /* 是否循环播放        */
    uint8_t          loop_max;/* 循环最多次数(0=不限) */
    const char*      file;    /* 资源文件(占位, 待客户) */
    const char*      note;    /* 中文示意             */
} sound_map_t;

/** 播放回调(宿主) PCM 播放 e.g. SDK 音频服务。用户在回调内做实际播放。 */
typedef void (*sound_playback_cb_t)(const sound_map_t* m, int loop_left);

/* ---- 语义表与查询(voice_cmd 范式) ---- */
extern const sound_map_t  sound_maps[];
extern const unsigned     sound_maps_cnt;
const sound_map_t* sound_map_find(sound_event_id_e ev);

/* ---- 生命周期 ---- */
int sound_effect_init(void);
int sound_effect_deinit(void);
int sound_effect_is_started(void);

/* ---- 播放控制 ---- */
/** 触发一个音效事件。按映射查表 + 优先级调度。
 *  返回 1=进入播放(或抢占) 0=被丢(void) <0=未知事件。 */
int sound_effect_play(sound_event_id_e ev);
int sound_effect_stop(sound_event_id_e ev);

/* ---- 订阅实际播放(宿主) ---- */
int sound_effect_set_playback_cb(sound_playback_cb_t cb);

/* ---- 当前播放(调试/状态) ---- */
int sound_effect_active(sound_event_id_e* out_ev); /* 0=无, 1=有 */

/* ---- 统计 ---- */
int sound_effect_get_stats(sound_effect_stats_t* out);

#else /* MW_SOUND_ENABLE=0: 空转内联桩 */
typedef void (*sound_playback_cb_t)(const void* m, int loop_left);
static inline int sound_effect_init(void){return -1;}
static inline int sound_effect_deinit(void){return 0;}
static inline int sound_effect_is_started(void){return 0;}
static inline int sound_effect_play(sound_event_id_e ev){(void)ev;return -1;}
static inline int sound_effect_stop(sound_event_id_e ev){(void)ev;return -1;}
static inline int sound_effect_set_playback_cb(sound_playback_cb_t cb){(void)cb;return -1;}
static inline int sound_effect_active(sound_event_id_e* o){(void)o;return 0;}
static inline int sound_effect_get_stats(sound_effect_stats_t* o){(void)o;return -1;}
#endif /* MW_SOUND_ENABLE */

#ifdef __cplusplus
}
#endif
#endif /* __SOUND_EFFECT_H__ */