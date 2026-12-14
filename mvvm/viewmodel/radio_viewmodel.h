#ifndef RADIO_VIEWMODEL_H
#define RADIO_VIEWMODEL_H

#include "../model/radio_model.h"
#include <stddef.h>

/** 展示通知在消费线程执行；上下文由 View 持有至 stop 返回。 */
typedef void (*radio_viewmodel_changed_cb_t)(void *context);

/** 页面持有的纯 C 业务实例；单消费线程使用，借用共享 Model，停止后方可释放。 */
typedef struct {
    const radio_model_t *model; /**< 借用共享快照，静态生命周期。 */
    unsigned subscription; /**< 自有 Model 订阅，0 表示未订阅。 */
    int minimum; /**< 当前地区频段下限，kHz。 */
    int maximum; /**< 当前地区频段上限，kHz。 */
    int step; /**< 当前地区调谐步长，kHz。 */
    int selected; /**< 按频率匹配的零起始收藏索引，-1 表示未收藏。 */
    int save_slot; /**< 无空槽时收藏写入的零起始槽位。 */
    int band; /**< 上次派生的编码频段，-1 表示未派生。 */
    radio_viewmodel_changed_cb_t changed; /**< 借用展示回调，可空。 */
    void *context; /**< 借用上下文。 */
    bool started; /**< 是否已订阅并选择收音源。 */
} radio_viewmodel_t;

/** 初始化非空未启动实例，无服务调用。 */
void radio_viewmodel_init(radio_viewmodel_t *vm);
/** 订阅并选择收音源；vm 非空，回调可空，首次读取不通知。
 * 返回 0 表示请求受理，非发声确认；失败返回负 errno 并撤销订阅。 */
int radio_viewmodel_start(radio_viewmodel_t *vm, radio_viewmodel_changed_cb_t changed,
                          void *context);
/** 幂等注销非空实例；保留后台播放，不切换媒体源。 */
void radio_viewmodel_stop(radio_viewmodel_t *vm);
/** 格式化 kHz，FM 输出 MHz 两位小数，空槽输出 --。
 * buffer 非空且借用，size 为字节容量，0 不写入，无返回值。 */
void radio_viewmodel_format_frequency(int frequency, char *buffer, size_t size);
/** 将零起始步数限制到范围并转换为 kHz；vm 非空且已启动，不访问服务。 */
int radio_viewmodel_frequency(const radio_viewmodel_t *vm, int position);
/** 开始手动拖动前停止扫描；vm 非空且已启动，返回 0 或负 errno。 */
int radio_viewmodel_begin_tune(radio_viewmodel_t *vm);
/** 提交范围内 kHz 调谐；vm 非空且已启动，0 表示已提交 void 服务接口，非硬件确认。 */
int radio_viewmodel_tune(radio_viewmodel_t *vm, int frequency);
/** 长按单次步进，up 为方向；vm 非空且已启动，先停扫描，返回服务结果。 */
int radio_viewmodel_step(radio_viewmodel_t *vm, bool up);
/** 切换扫描/停止；type 为 VS_RADIO_SCAN_AS/UP/DOWN，AS 最多保存 18 台。
 * vm 非空且已启动，返回服务结果或负 errno。 */
int radio_viewmodel_scan(radio_viewmodel_t *vm, int type);
/** 选择零起始槽位；空槽仅记录保存位置。vm 非空且已启动，返回 0 或负 errno。 */
int radio_viewmodel_select(radio_viewmodel_t *vm, int slot);
/** 保存当前频率到零起始槽位；vm 非空且已启动，失败不提交候选表，返回服务结果。 */
int radio_viewmodel_save(radio_viewmodel_t *vm, int slot);
/** 收藏依次选择当前收藏、首个空槽、最近选择槽；返回保存结果。vm 非空且已启动。 */
int radio_viewmodel_favorite(radio_viewmodel_t *vm);
/** 切换输出与收音静音；第二阶段失败尝试恢复输出，返回原始错误。
 * vm 非空且已启动；回滚失败时两层可能不一致，快照仅反映收音状态。 */
int radio_viewmodel_toggle_mute(radio_viewmodel_t *vm);

#endif
