#ifndef __VOICE_CMD_H__
#define __VOICE_CMD_H__

/**
 * @file voice_cmd.h
 * @brief 在线语音指令语义表(module/voice) -- 指令元数据 + 查找接口
 *
 * 数据源: 《YTD-Y20在线语音指令清单-2026.08.31-华镇回复》xlsx —— 语音优先级
 * sheet 逐条提取(域/ID/Intent/优先级)。操作码形态 = 文档 ID 字符串("N01")，
 * 串口收到的操作码即这三字符/四字符 ID。本表只表达"语义"，不含任何具体
 * 功能调用(占位框架)。
 */
#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/** 功能域(字符串，便于日志/门面透传) */
#define VOICE_DOMAIN_NAV       "Navigation"
#define VOICE_DOMAIN_POI       "POI"
#define VOICE_DOMAIN_SMARTAI   "Smart AI"
#define VOICE_DOMAIN_VEHICLE   "Vehicle"
#define VOICE_DOMAIN_MEDIA     "Media"
#define VOICE_DOMAIN_PHONE     "Phone"
#define VOICE_DOMAIN_RIDEDATA  "Ride Data"
#define VOICE_DOMAIN_SAFETY    "Safety"
#define VOICE_DOMAIN_CAMERA    "Camera"
#define VOICE_DOMAIN_REARVIEW  "Rear View"
#define VOICE_DOMAIN_VEHCtrl   "Vehicle Control"

/** 优先级 */
#define VOICE_PRIO_A 'A'   /* 必做 */
#define VOICE_PRIO_B 'B'   /* 建议做 */
#define VOICE_PRIO_C 'C'   /* 待评估 */

/** 一条指令的语义元数据(只读静态表，见 voice_cmd.c) */
typedef struct {
    uint8_t  prio;        /* 优先级 VOICE_PRIO_*  */
    const char* id;       /* 操作码 ID("N01")     */
    const char* domain;   /* 功能域                */
    const char* intent;   /* 功能/Intent(中文示意) */
} voice_cmd_t;

/* ---- 只读指令表(voice_cmd.c 定义；用于遍历/log/调试) ---- */
extern const voice_cmd_t voice_cmds[];
extern const unsigned    voice_cmds_cnt;

/** 按 ID 字符串查找指令；id_len 不传 \0，匹配成功返回条目指针，否则 NULL。
 *  界外保护：id 含非法字符/超长直接失败(避免误匹配)。 */
const voice_cmd_t* voice_cmd_find(const char* id, int id_len);

#ifdef __cplusplus
}
#endif
#endif /* __VOICE_CMD_H__ */