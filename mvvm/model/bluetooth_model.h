#ifndef BLUETOOTH_MODEL_H
#define BLUETOOTH_MODEL_H
#include <bluetooth/vs_bt.h>

/** 蓝牙连接域共享原始快照；UI 线程持有，不含控件或资源。 */
typedef struct {
    vs_bt_snapshot_t snapshot;
    bool valid;
} bluetooth_model_t;
/** 回调在 VS 消费线程执行；快照借用至最后一位订阅者退出。 */
typedef void (*bluetooth_model_cb_t)(unsigned changes, void *context);
/** 首次订阅注册来源并读取初值，最多八位；失败返回负 errno，out 不变。 */
int bluetooth_model_subscribe(bluetooth_model_cb_t callback, void *context, unsigned *out);
/** UI 线程注销；最后一位退出释放 VS 订阅。 */
void bluetooth_model_unsubscribe(unsigned handle);
/** 订阅期间有效的只读共享快照。 */
const bluetooth_model_t *bluetooth_model_get(void);
#endif
