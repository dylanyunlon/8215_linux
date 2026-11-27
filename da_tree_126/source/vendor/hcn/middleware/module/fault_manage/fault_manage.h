#ifndef __FAULT_MANAGE_H__
#define __FAULT_MANAGE_H__

/**
 * @file fault_manage.h
 * @brief 故障管理模块(module/fault_manage) -- 公开 API（占位框架）
 *
 * 定位《产品功能清单SoC端分析与中间件实现规划》P1#9: MCU 上报故障码登记/
 * 一二级(红/黄)分级/清除/当前故障查询; 对接音效(故障提示)与底部消息。
 * 数据已由  coms_parse 发布(VEH_FAULT_CODE/VEH_FAULT_LEVEL), 本模块负责
 * 维护活跃故障表 + 分级, 并联动 notify/sound_effect(默认关, 空桩安全)。
 */
#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "dev_config.h"

/* ---- 故障分级(数值大=更严重; 二级黄, 一级红最严重) ----
 * 设计意图: "一级(红)"最严重 → 数值最大, 使 report 内 `cur.level < new.level`
 *           的比较即"是否更严重"。对接 coms_parse 的 VEH_FAULT_LEVEL 映射 [TODO]。 */
typedef enum {
    FAULT_LEVEL_NONE = 0,
    FAULT_LEVEL_2 = 1,      /* 二级(黄): 需提示但不立即     */
    FAULT_LEVEL_1 = 2,      /* 一级(红): 需立即关注(最严重) */
    FAULT_LEVEL_MAX = 3
} fault_level_e;

/** 单故障登记(只读; 供查询) */
typedef struct {
    uint16_t      code;    /* 故障码(协议)           */
    fault_level_e level;   /* 分级                   */
    uint32_t      ts_ms;   /* 首次登记时间(osal_tick) */
} fault_record_t;

#if MW_FAULT_MANAGE_ENABLE

/** 当前活跃故障表上限 */
#define FAULT_MAX    MW_FAULT_MANAGE_MAX

/* ---- 生命周期 ---- */
int fault_manage_init(void);
int fault_manage_deinit(void);
int fault_manage_is_started(void);

/** MCU 上报故障: 登记/升级。code<=0 或级别非法返回 -1; 0=已登记/更新。
 *  注意: 调用点(coms_parse 故障命令处 或 vehicle_param 订阅) [TODO]。 */
int fault_manage_report(uint16_t code, fault_level_e level);

/** 清除指定故障码(故障消失)。返回 1=清到, 0=无此故障。 */
int fault_manage_clear(uint16_t code);
/** 清除全部故障(如故障自检清零)。 */
int fault_manage_clear_all(void);

/** 查询当前活跃故障。out 可为 NULL(只数)。返回写出的条数。 */
int fault_manage_query(fault_record_t* out, int max_out);

/** 当前活跃故障条数。 */
int fault_manage_active_count(void);

/** 是否有 >= 某级别的故障(如一级故障响应)。 */
int fault_manage_has_level(fault_level_e min_level);

#else /* MW_FAULT_MANAGE_ENABLE=0: 空转内联桩 */
/* fault_record_t/fault_level_e 已在文件头无条件定义, 此处不再重复 typedef */
static inline int fault_manage_init(void){return -1;}
static inline int fault_manage_deinit(void){return 0;}
static inline int fault_manage_report(uint16_t c, fault_level_e l){(void)c;(void)l;return -1;}
static inline int fault_manage_clear(uint16_t c){(void)c;return 0;}
static inline int fault_manage_clear_all(void){return 0;}
static inline int fault_manage_query(fault_record_t* o,int m){(void)o;(void)m;return 0;}
static inline int fault_manage_active_count(void){return 0;}
static inline int fault_manage_has_level(fault_level_e l){(void)l;return 0;}
#endif /* MW_FAULT_MANAGE_ENABLE */

#ifdef __cplusplus
}
#endif
#endif /* __FAULT_MANAGE_H__ */