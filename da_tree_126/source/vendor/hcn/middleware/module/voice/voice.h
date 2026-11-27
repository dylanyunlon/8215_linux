#ifndef __VOICE_H__
#define __VOICE_H__

/**
 * @file voice.h
 * @brief 在线语音指令模块(module/voice) -- 公开 API（占位框架）
 *
 * 定位: 经独立串口(可配 MW_VOICE_UART_DEV)接收语音识别模块发来的
 * "文档 ID 字符串"操作码("N01"/"V01"/"C01"...), 经 voice_cmd 语义表
 * 查表映射到 功能域/Intent, 统一抛给宿主回调。
 *
 * 占位约定(本阶段):
 *   - 只做 接收 -> 语义化 骨架, 不调用任何具体功能模块;
 *   - 识别到的指令仅在 log + 事件回调暴露, 具体执行留待对接到
 *     vehicle_services / 各功能模块(见男场 TODO)。
 *   - 总开关 MW_VOICE_ENABLE, 传输独立 HAL UART。关闭时空转内联桩。
 */
#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "dev_config.h"
#include "voice_cmd.h"

/* ---- 运行统计 ---- */
typedef struct {
    uint32_t rx_bytes;   /* 串口累积读取字节数     */
    uint32_t lines_ok;   /* 解析出完整操作码行数   */
    uint32_t cmd_ok;     /* 查表命中的指令条数     */
    uint32_t cmd_unknown;/* 未登记的操作码条数     */
    uint32_t bad_line;   /* 非法/空行              */
} voice_stats_t;

#if MW_VOICE_ENABLE

/**
 * 识别到一条指令的事件回调。占位语义: 只通知宿主，不执行。
 *  - 在 rx 线程上下文同步调用, 必须秒返;
 *  - cmd 指向静态语义表条目, 仅回调返回前有效;
 *  - raw 为原始ID字符串(栈内), 仅回调返回前有效。
 */
typedef void (*voice_event_cb_t)(const voice_cmd_t* cmd, const char* raw);

/* ---- 生命周期 ---- */
int voice_init(void);
int voice_deinit(void);
int voice_is_started(void);

/* ---- 事件订阅 ---- */
int voice_set_event_cb(voice_event_cb_t cb);

/* ---- 占位下发(可选, 供确认/下发反馈; 同步 write, 未开 tx 线程) ---- */
int voice_send_raw(const char* bytes, int len);

/* ---- 运行统计(跨 init/deinit 累计, out=NULL 返回 -1) ---- */
int voice_get_stats(voice_stats_t* out);

#else /* MW_VOICE_ENABLE=0: 空转内联桩 */
typedef void (*voice_event_cb_t)(const voice_cmd_t* cmd, const char* raw);
static inline int voice_init(void) { return -1; }
static inline int voice_deinit(void) { return 0; }
static inline int voice_is_started(void) { return 0; }
static inline int voice_set_event_cb(voice_event_cb_t cb) { (void)cb; return -1; }
static inline int voice_send_raw(const char* b, int l) { (void)b; (void)l; return -1; }
static inline int voice_get_stats(voice_stats_t* out) { (void)out; return -1; }
#endif /* MW_VOICE_ENABLE */

#ifdef __cplusplus
}
#endif
#endif /* __VOICE_H__ */