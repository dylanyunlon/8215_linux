#ifndef VS_NAVIGATION_H
#define VS_NAVIGATION_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/** 导航值快照，由调用者持有；0 表示无有效距离/时间，65535 为未知路口距离。
 * icon 为既有导航资源编号；此快照不宣称 SDK 已连接，连接状态仍读 VS 信号。 */
typedef struct {
    int nav_type;
    int light_state;
    uint16_t countdown_seconds;
    uint16_t distance_to_light;
    uint8_t icon;
    int gps_signal;
    int deviation;
    uint16_t remaining_time_minutes;
    int32_t road_distance_m;
    int32_t destination_distance_m;
} vs_navigation_t;
/** 消费线程复制快照；成功 0，无后端 -ENODEV，无数据 -ENODATA；失败不修改 out。 */
int vs_navigation_get(vs_navigation_t *out);
/** 将导航设备名复制到调用者缓冲；成功 0，空间不足 -ENOSPC，失败不修改输出。 */
int vs_navigation_device_name(char *out, size_t capacity);
#ifdef __cplusplus
}
#endif
#endif
