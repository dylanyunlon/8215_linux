#ifndef LAUNCHER_VIEWMODEL_H
#define LAUNCHER_VIEWMODEL_H
#include "../model/vehicle_model.h"
#include "../model/media_model.h"
#include "../model/radio_model.h"
#include "../model/settings_model.h"
#ifdef HCN_APP_HAVE_BT
#include "../model/bluetooth_model.h"
#endif
#include <stdbool.h>

typedef enum {
    LAUNCHER_MEDIA_MUSIC,
    LAUNCHER_MEDIA_RADIO,
    LAUNCHER_MEDIA_BLUETOOTH,
    LAUNCHER_MEDIA_BT_SETTINGS
} launcher_media_t;

enum {
    LAUNCHER_CHANGED_VEHICLE = 1u,
    LAUNCHER_CHANGED_CLOCK = 2u,
    LAUNCHER_CHANGED_MEDIA = 4u,
    LAUNCHER_CHANGED_BLUETOOTH = 8u,
    LAUNCHER_CHANGED_PRESENTATION = 16u,
    LAUNCHER_CHANGED_ALL = 31u
};
/** 通知在 UI 消费线程执行；回调仅渲染，不重入 VS 派发或销毁此实例。 */
typedef void (*launcher_changed_cb_t)(unsigned changes, void *context);

/** Launcher 的展示状态；页面拥有实例，Model 指针在订阅期间借用。
 *  业务源选择与投屏互斥属于本页面策略，不写入共享车辆 Model。 */
typedef struct {
    const vehicle_model_t *vehicle;
    const media_model_t *media_model;
    const radio_model_t *radio;
#ifdef HCN_APP_HAVE_BT
    const bluetooth_model_t *bluetooth;
#endif
    uint32_t vehicle_subscription;
    unsigned media_subscription;
    unsigned radio_subscription;
    unsigned settings_subscription;
    unsigned bluetooth_subscription;
    launcher_changed_cb_t changed;
    void *context;
    launcher_media_t media;
    bool projection;
    bool projection_connected;
    bool scan_pending;
    bool power_seen;
    bool started;
    char speed[16];
    char speed_unit[8];
    char date[32];
    char battery[24], rpm[24], ambient[24], coolant[24], odometer[32], trip[32];
    int battery_level; /**< 0..8，-1 无有效数据。 */
    int coolant_level; /**< 0..8，-1 开路或无有效数据。 */
    bool playing;
    char title[256], artist[256], frequency[32];
} launcher_viewmodel_t;

/** 启动订阅并构造首屏展示；失败回滚全部订阅，返回负错误。 */
int launcher_viewmodel_start(launcher_viewmodel_t *vm, launcher_changed_cb_t changed,
                             void *context);
/** 先停止订阅再释放 View；UI 线程调用，可重复停止。 */
void launcher_viewmodel_stop(launcher_viewmodel_t *vm);
/** 切源先停原源；失败保留当前展示，成功清除大投屏。 */
int launcher_viewmodel_select(launcher_viewmodel_t *vm, launcher_media_t media);
/** 执行媒体/蓝牙语义命令，不涉及页面导航和控件。 */
int launcher_viewmodel_command(launcher_viewmodel_t *vm, const char *command);
/** 外部 SDK 接入投屏连接状态的入口；无 UI 引擎类型。 */
void launcher_viewmodel_projection(launcher_viewmodel_t *vm, bool connected);
#endif
