#ifndef __UART_KEY_H__
#define __UART_KEY_H__

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 模块内部键值/动作，不是 MCU 线协议编码；协议桥接层须显式转换。
 * K1～K5 与 key_common.h 的 UP/DOWN/SET/BACK/ENTER 一一对应。 */
typedef enum {
    KEY_INPUT_K1 = 1, /* UP_KEY_* */
    KEY_INPUT_K2 = 2, /* DOWN_KEY_* */
    KEY_INPUT_K3 = 3, /* SET_KEY_* */
    KEY_INPUT_K4 = 4, /* BACK_KEY_* */
    KEY_INPUT_K5 = 5, /* ENTER_KEY_* */
} key_input_id_e;

typedef enum {
    KEY_INPUT_RELEASED = 0x00,
    KEY_INPUT_PRESSED = 0x01,
} key_input_action_e;

/**
 * @brief 启动串口按键专用队列和分发线程（幂等），须在开启 MCU 输入前调用。
 *        成功后资源常驻至进程退出；不得在串口解析回调中初始化。
 * @return 0 成功，-1 初始化失败
 */
int key_input_init(void);

/**
 * @brief 接收一个按键状态采样（按下/释放），完成单击、长按判定后投递
 *        key_event_e 到有界 FIFO，由 key_dispatch 线程调用 send_key_event。
 *
 *        判定规则（按 KeyID 独立计时，时间源 osal_tick_ms）：
 *        - 释放时按下时长 < 1s：发送短按事件。
 *        - 按住满 1s：发送长按事件；KEY_INPUT_K1/K2 在释放前每满 1s 再发一次，
 *          KEY_INPUT_K3/K4/K5 只发一次，须释放后才能开始下一次按键。
 *        - 重复的按下（未释放）和重复的释放被忽略；释放会清空该键的计时状态。
 *
 *        纯事件驱动：不新增定时线程，长按事件在 1s 边界之后的下一帧采样到达时补发；
 *        是否产生长按只取决于按下到释放的实际时长，与采样间隔无关。
 *        不等待队列空位；仅用于线程上下文，不可在 ISR 调用。
 * @return 0 已处理（不代表已入队），1 已产生事件但队列满被丢弃，
 *         -1 非法键值/动作、未初始化
 */
int key_input_event(uint8_t key_id, uint8_t action);

#ifdef __cplusplus
}
#endif

#endif /* __UART_KEY_H__ */
