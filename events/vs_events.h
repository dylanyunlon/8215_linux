#ifndef VS_EVENTS_H
#define VS_EVENTS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 固定服务及平台数据源任务槽；状态事件合并，命令及载荷仍由各服务自己的队列保管。 */
typedef enum {
    VS_EVENT_SIGNAL,
    VS_EVENT_SETTING,
    VS_EVENT_DATETIME,
    VS_EVENT_MEDIA,
    VS_EVENT_BLUETOOTH,
    VS_EVENT_RADIO,
    VS_EVENT_DVR, /**< DVR 协议状态、文件列表或预览帧来源通知。 */
    VS_EVENT_VEHICLE_EVENT, /**< 车辆事件 FIFO 就绪或溢出，载荷不在执行器中合并。 */
    VS_EVENT_COUNT
} vs_event_t;

/** 回调只在调用 vs_events_dispatch 的唯一消费线程执行，context 为借用指针。 */
typedef void (*vs_event_cb_t)(void *context);

/** 消费线程安装/解除任务；解除会清除该槽的事件及到期任务。不得在生产线程修改绑定。 */
void vs_events_bind(vs_event_t event, vs_event_cb_t callback, void *context);
/** 任意线程提交任务并唤醒消费线程；不执行回调，同一任务多次提交会合并。 */
void vs_events_raise(vs_event_t event);
/** 任意线程设置一次性延迟任务，单位 ms；保留更早的到期时间，不清除已提交事件。 */
void vs_events_schedule(vs_event_t event, uint32_t delay_ms);
/** 任意线程提交通用一次性任务，以 callback/context 合并重复提交并唤醒消费线程。
 *  context 为借用指针，须存活至任务执行；回调在 UI 消费线程执行。
 *  最多暂存 16 个不同任务，成功返回 0，参数无效或队列满返回负 errno。
 *  服务域事件仍使用 bind/raise；本接口用于适配器自己的队列，不增加应用事件类型。 */
int vs_events_post(vs_event_cb_t callback, void *context);
/** 消费线程执行本轮已就绪任务；回调中新提交的任务保留到下一轮，禁止重入。 */
int vs_events_dispatch(void);
/** 消费线程等待事件或最近到期任务，最多 timeout_ms；UINT32_MAX 表示不限时。 */
void vs_events_wait(uint32_t timeout_ms);

/** 返回进程单调时钟毫秒；任意线程可读，仅用于间隔/截止时间，不是日历时间。 */
uint64_t vs_events_now_ms(void);

#ifdef __cplusplus
}
#endif
#endif
