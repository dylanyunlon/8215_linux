#ifndef HCN_DVR_MODEL_H
#define HCN_DVR_MODEL_H
#include <dvr/vs_dvr.h>
#include <stddef.h>
/** UI 线程独占的实际数据；帧缓冲由 Model 持有，close/resize 后失效。 */
typedef struct {
    vs_dvr_status_t status;
    vs_dvr_file_t files[VS_DVR_MODE_NUM][VS_DVR_FILELIST_MAX];
    int list_mode; /**< 最近完成的列表模式，-1 表示没有已完成列表。 */
    uint8_t *rgba;
    int width, height; /**< Model 所有的 RGBA8888 缓冲尺寸，单位像素。 */
    uint32_t frame_seq;
    bool software_frame; /**< 当前 rgba 已取到有效软件帧；false 时由 View 显示提示。 */
} dvr_model_t;
/** Model 在首订阅建立 VS 来源，末退订释放；回调只在消费线程执行。 */
typedef void (*dvr_model_changed_cb_t)(unsigned changes, void *context);
/** 最多 8 个消费者；成功 0 并写句柄，失败负 errno，out 失败保持原值。
 * 先订阅后读 get 初值；允许回调中退订/重订，所有接口仅同一消费线程调用。 */
int dvr_model_subscribe(dvr_model_changed_cb_t callback, void *context, unsigned *out);
/** 只解除本句柄，最后退订释放帧缓冲；失效句柄返回负 errno。 */
int dvr_model_unsubscribe(unsigned subscription);
/** 以下接口仅 UI 消费线程调用；get 返回借用只读快照。 */
const dvr_model_t *dvr_model_get(void);
/** 消费 VS 合并通知位，复制服务快照；仅 FRAME 事件取像素，不发请求。 */
void dvr_model_update(unsigned changes);
/** 像素尺寸必须为正；成功保有缓冲返回 true，失败保留旧缓冲返回 false。 */
bool dvr_model_resize(int width, int height);
/** 无订阅时释放帧缓冲并清空状态、列表；仍有消费者时不操作。 */
void dvr_model_close(void);
/** mode 为 VS_DVR_MODE_*，index 为零起列表位置；复制到 out，0 成功，-1 无效。 */
int dvr_model_file(int mode, uint16_t index, vs_dvr_file_t *out);
#endif
