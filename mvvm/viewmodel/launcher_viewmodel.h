#ifndef LAUNCHER_VIEWMODEL_H
#define LAUNCHER_VIEWMODEL_H
#include "../model/vehicle_model.h"
#include "../model/media_model.h"
#include "../model/radio_model.h"
#include "../model/settings_model.h"
#include "../model/projection_model.h"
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
    unsigned projection_subscription;
    launcher_changed_cb_t changed;
    void *context;
    launcher_media_t media;
    bool projection;
    bool projection_connected;
    bool projection_pending;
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
/** UI 消费线程提交投屏矩形，vm 必须已启动；region 为调用期间借用指针，不保存。
 *  坐标和尺寸单位为逻辑屏幕像素；x/y 非负，width/height 为正。
 *  vm 无效、未启动或矩形非法返回 -EINVAL，其余结果由 VS 透传。
 */
int launcher_viewmodel_projection_region(launcher_viewmodel_t *vm,
                                         const vs_projection_region_t *region);
/** UI 消费线程转发投屏触摸，vm 必须已启动；pressed 表示按下，x/y 为逻辑屏幕像素。
 *  vm 无效或未启动返回 -EINVAL，其余结果由 VS 透传，包括区域外按下的 -ERANGE。
 *  释放允许在区域外，坐标转换与裁剪由后端处理。
 */
int launcher_viewmodel_projection_touch(launcher_viewmodel_t *vm, bool pressed, int x, int y);
/** UI 消费线程隐藏投屏并取消未完成的连接意图，vm 必须已启动。
 *  vm 无效或未启动返回 -EINVAL，其余结果由 VS 透传；0 仅表示请求成功。
 *  不断开已建立会话，展示状态等待 Model 事件更新。
 */
int launcher_viewmodel_projection_hide(launcher_viewmodel_t *vm);
/** 旧页面兼容入口；忽略 connected，仅从共享 Model 刷新展示，不接受伪造连接状态。 */
void launcher_viewmodel_projection(launcher_viewmodel_t *vm, bool connected);
#endif
