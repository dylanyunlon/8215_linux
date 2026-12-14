#ifndef HCN_MEDIA_MODEL_H
#define HCN_MEDIA_MODEL_H
#include <media/vs_media.h>
/** UI 消费线程共享的实际状态单例；不包含显示缓存。 */
typedef struct {
    vs_music_snapshot_t music;
    vs_bt_music_snapshot_t bluetooth;
    vs_media_source_t source;
} media_model_t;
typedef void (*media_model_changed_cb_t)(unsigned changes, void *context);
/** UI 线程注册；context 覆盖订阅期，不立即回调；0 成功，负 errno 失败。 */
int media_model_subscribe(media_model_changed_cb_t cb, void *context, unsigned *out);
/** UI 线程注销；末个订阅释放 VS 订阅；0 成功，负 errno 表示非法或过期句柄。 */
int media_model_unsubscribe(unsigned subscription);
/** 借用只读单例，不可释放；至少一个订阅存在时由事件更新，仅 UI 线程访问。 */
const media_model_t *media_model_get(void);
#endif
