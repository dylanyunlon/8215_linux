#ifndef __VEHICLE_SERVICES_H__
#define __VEHICLE_SERVICES_H__

/**
 * @file vehicle_services.h
 * @brief 车机服务层 —— 应用侧唯一的中间件门面（facade）
 *
 * 本层向 application 提供不含中间件类型的服务契约。新业务通过本层访问
 * 底层服务；旧页面尚存的直接中间件接口按标准化计划继续迁移。
 * 本层不依赖 UI 模型或 GUI 引擎。
 *
 * 职责：
 *   - 引导中间件：vs_init() 内部调用 mw_init()，拉起 osal/定时器/条件模块
 *     （如 CAN 收发线程、看门狗等），应用无需关心；
 *   - 数据订阅/映射：注册 vehicle_param 变更回调并转发给 UI 订阅者；
 *   - 稳定访问接口：vs_signal_read 与语义命令隔离底层数据 ID，UI 只依赖本层。
 *
 * 用法（进程入口，仅此一处）：
 *   vs_init();                              // 引导中间件 + 注册 vehicle_param 回调
 *   int32_t spd = vs_signal_get(VS_SIGNAL_SPEED);  // 按强类型信号读当前值
 *   // UI 入口统一使用 hcn_service_events_process/wait；业务层只订阅，不手动派发。
 */

#include "signal/vs_signal.h"
#include "vehicle_event/vs_vehicle_event.h"
#include "vehicle_control/vs_vehicle_control.h"
#include "settings/vs_settings.h"
#include "radio/vs_radio.h"
#include "dvr/vs_dvr.h"
#include "media/vs_media.h"
#include "bluetooth/vs_bt.h"
#include "navigation/vs_navigation.h"
#include "projection/vs_projection.h"

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

/** 系统本地时间值对象；完整年、month=1..12，调用者持有，不携带时区偏移。 */
typedef struct {
    int32_t year;
    int32_t month;
    int32_t day;
    int32_t hour;
    int32_t minute;
    int32_t second;
} vs_datetime_t;

/** VS 编译期服务能力；支持表示实现已编入，不表示外设已连接或初始化成功。 */
typedef enum {
    VS_CAP_SIGNALS = 0,
    VS_CAP_SETTINGS,
    VS_CAP_RADIO,
    VS_CAP_DVR,
    VS_CAP_BACKLIGHT,
    VS_CAP_LIGHT_SENSOR,
    VS_CAP_STORAGE,
    VS_CAP_ARM2,
    VS_CAP_COUNT
} vs_capability_e;

/** 查询当前后端支持的服务；非法编号返回 false，无需初始化，可由任意线程调用。
 *  PC 返回其模拟后端的能力，不能据此推断设备硬件能力。 */
bool vs_has_capability(vs_capability_e capability);

/** 仅引导底层公共服务，不启动 VS 信号订阅；用于将系统启动与应用访问分开。
 *  同一消费线程调用，成功幂等，失败可重试；返回 0 或底层启动失败 -1。
 *  PC 后端不启动真实中间件，直接返回 0。 */
int vs_boot(void);

/** 初始化：引导中间件(mw_init，仅首次)并注册 vehicle_param 变更回调。
 *  幂等。返回 0=成功，-1=中间件启动失败。
 *  调试：环境变量 HCN_VS_MOCK=1 时改为启动 mock 车辆信号源（默认关闭）；
 *  mock 只覆盖 VS_SIGNAL_*，其它中间件服务仍正常初始化。 */
int vs_init(void);

/** 停止 mock 并解绑服务回调；不释放进程共享的中间件实例。 */
void vs_deinit(void);

/** 读取系统本地日期时间，month=1..12；成功返回 0，空输出或时间转换失败返回 -1。 */
int vs_datetime_get(vs_datetime_t *out);

/** 分钟级时间通知句柄；0 无效，不复用已发出的句柄。 */
typedef uint32_t vs_datetime_subscription_t;
/** 回调在消费线程执行；value 仅在回调内有效，需要保留时复制。
 *  按本地日期/小时/分钟变化通知，非秒级；context 由调用方持有。 */
typedef void (*vs_datetime_cb_t)(const vs_datetime_t *value, void *context);
/** 注册分钟通知，最多 8 项；首次快照主动 get，执行器会合并补发当前分钟。
 *  out 非空，失败保持输出；返回 0 或负 errno。注册、注销、派发由同一
 *  消费线程串行执行，可在回调注销，禁止回调重入派发或销毁服务。 */
int vs_datetime_subscribe(vs_datetime_cb_t callback, void *context,
                          vs_datetime_subscription_t *out);
/** 注销句柄；成功 0，非法 -EINVAL，不存在 -ENOENT。 */
int vs_datetime_unsubscribe(vs_datetime_subscription_t subscription);
/** 主循环推进分钟数据源；不创建线程/定时器，不调用任何 UI。
 *  无订阅时不读时钟；有订阅时仅跨分钟或读取失败后的新一秒读取日期时间。
 *  返回回调次数，重入返回 -EBUSY。休眠恢复或校时后读取当前值，不补放历史分钟。 */
int vs_datetime_dispatch(void);

/** 设置本地系统时间，year=1970..9999、month=1..12；拒绝无效日期及归一化溢出。
 * 成功返回 0；非法参数 -EINVAL，系统调用失败返回负 errno。PC 返回 -ENOTSUP，
 * 不修改开发机时钟。设置失败不能当作持久化成功；此接口不承诺 RTC 同步。 */
int vs_datetime_set(const vs_datetime_t *value);

typedef enum {
    VS_LIGHT_UNKNOWN = 0,
    VS_LIGHT_VERY_DARK,
    VS_LIGHT_DARK,
    VS_LIGHT_NORMAL,
    VS_LIGHT_BRIGHT,
    VS_LIGHT_VERY_BRIGHT
} vs_light_level_e;

typedef struct {
    bool valid;
    uint16_t raw;
    uint8_t level;
    uint8_t auto_mode;
    uint8_t display_mode;
    uint8_t suggested_backlight_level;
    uint8_t suggested_brightness_percent;
} vs_light_status_t;

typedef enum {
    VS_DISPLAY_DAY = 0,
    VS_DISPLAY_NIGHT = 1,
    VS_DISPLAY_AUTO = 2,
    VS_DISPLAY_UNKNOWN = 255
} vs_display_mode_e;

/** 读取光感与自动主题状态到 status；空指针或底层失败返回 -1，是否有效应检查 valid。 */
int vs_light_status_get(vs_light_status_t *status);

/** 通知 OTA 页面状态：0 未进入、1 进入、2 退出；非法值返回 -1，否则返回 0。 */
int vs_ota_page_set(int state);

/** 确认已处理里程变化标志；保留原有单消费方清零语义，不提供任意信号写入口。 */
void vs_mileage_change_ack(void);

/** 里程单位：0=公制(km/h)，1=英制(mph)。 */
int vs_unit_get(void);

/** 保存里程单位；参数沿用中间件单位约定，返回 0 成功、-1 失败。 */
int vs_unit_set(int unit);

typedef enum {
    VS_THEME_MODE_DAY = 0,
    VS_THEME_MODE_NIGHT,
    VS_THEME_MODE_AUTO,
} vs_theme_mode_e;

/** 读取用户主题偏好；参数未恢复或值无效时返回 AUTO，区别于当前生效的日夜模式。 */
vs_theme_mode_e vs_theme_mode_get(void);

/** 保存 DAY/NIGHT/AUTO 主题偏好；非法模式或保存失败返回 -1。 */
int vs_theme_mode_set(vs_theme_mode_e mode);

/** 读取持久化语言，读取失败返回 0；当前 0=中文、1=英文。 */
uint8_t vs_language_get(void);

/** 保存语言选择，当前仅接受 0/1；返回 0 成功、-1 失败。 */
int vs_language_set(uint8_t language);

/* ==================== 存储插拔门面(封装 lib_mw 的 msg_manage) ====================
 * 边界约束：application 只见 vs_storage_*，不 include <mw/msg_manage.h>。
 * 回调在 msg_manage 的 poll 线程上下文执行，必须秒返(只读值/发消息)，
 * 禁止在其中阻塞或做重活。event 取 VS_STORAGE_*，media_type 取 VS_STORAGE_MEDIA_*。
 * ============================================================================= */
enum {
    VS_STORAGE_UNMOUNTED = 0,
    VS_STORAGE_MOUNTED = 1,
};
enum {
    VS_STORAGE_MEDIA_UNKNOWN = 0,
    VS_STORAGE_MEDIA_SD = 1,
    VS_STORAGE_MEDIA_USB = 2,
};
typedef void (*vs_storage_cb_t)(int event, const char *device, const char *mount_point,
                                const char *fs_type, int media_type);

/* 当前挂载快照(纯数据，不依赖 <mw/msg_manage.h>，供 UI 直接用) */
typedef struct {
    char device[64];
    char mount_point[128];
    char fs_type[16];
    int media_type; /* VS_STORAGE_MEDIA_* */
} vs_storage_info_t;

/** 复制挂载快照到 out，返回数量（<=cap）；参数错误、查询失败或模块未启用返回 -1。 */
int vs_storage_get_mounts(vs_storage_info_t *out, int cap);

/* ==================== ARM2 核间通信门面(封装 module/dualarm) ====================
 * 边界约束：application 只见 vs_arm2_*, 不 include <mw/dualarm.h>。
 * 回调在 dualarm parse 线程上下文执行, 必须秒返(只读值/发消息), 禁止阻塞。
 * send 全通; receive 默认不接收(MW_ARM2_COM_RX_MODULE=0xFF), 回调不触发。
 * ============================================================================= */
typedef void (*vs_arm2_cb_t)(uint32_t module, uint32_t msg_id, uint32_t p2, uint32_t p3,
                             uint32_t p4);

typedef struct {
    uint32_t frames_ok;
    uint32_t rx_drop;
    uint32_t tx_drop;
    uint32_t tx_fail;
    uint32_t pool_empty;
} vs_arm2_stats_t;

/** ARM2 通信初始化(幂等)。vs_init 不调; UI 首帧后按需。返回 0=成功, -1=失败 */
int vs_arm2_init(void);

/** 下发 16B 消息到 ARM2(module/msg_id 对齐 arm2system_service)。返回 0=成功 */
int vs_arm2_send(uint32_t module, uint32_t msg_id, uint32_t p2, uint32_t p3, uint32_t p4);

/** 订阅 ARM2->SoC 上报消息(单订阅者; 建议在 vs_arm2_init 后设)。
 *  receive 默认不接收, 回调不会被触发。返回 0=成功 */
int vs_arm2_subscribe(vs_arm2_cb_t cb);

/** 运行统计(跨 init/deinit 累计, out=NULL 返回 -1) */
int vs_arm2_get_stats(vs_arm2_stats_t *out);

/* ==================== User parameters (module/set_param) ==================== */
/** 查询中间件用户参数是否已恢复；未就绪时不应把默认值当作持久化结果。 */
bool vs_usr_param_ready(void);

/* ==================== Backlight (module/backlight) ==================== */
/* No-op when the board does not enable backlight PWM. */
/** 设置底层背光档位；未启用 PWM 时无操作。百分比调节优先使用 brightness 接口。 */
void vs_backlight_set(int level);

/** 设置手动亮度，范围 0..100；越界或未启用 PWM 返回 -1，否则返回底层结果。 */
int vs_brightness_set_percent(int percent);

/** 读取亮度百分比与自动亮度开关；两个输出均须非空，失败不更新输出。 */
int vs_brightness_get(int *percent, bool *auto_enabled);

/** 切换自动亮度开关；未启用 PWM 返回 -1，否则返回底层结果。 */
int vs_brightness_set_auto(bool enabled);

/* ==================== SoC version (common/utils) ==================== */
/** 返回底层 SoC 版本字符串；指针由底层持有，调用方不得释放。 */
const char *vs_soc_version(void);

/* ==================== Key events (module/key_module) ==================== */
typedef void (*vs_key_cb_t)(uint8_t event);

/** 注册底层按键回调，返回底层结果；回调中应投递事件，避免阻塞与直接操作 UI。 */
int vs_key_cb_set(vs_key_cb_t cb);

/* ==================== Device state (module/dev_state) ==================== */
/** 更新开机动画状态；state 沿用中间件 animation_state_e 编码。 */
void vs_boot_anim_set(int state);

/** 读取开机动画状态，编码与 vs_boot_anim_set 一致。 */
int vs_boot_anim_get(void);

/** 更新自检状态；state 沿用中间件 check_self_state_e 编码。 */
void vs_check_self_set(int state);

/** 读取自检状态，编码与 vs_check_self_set 一致。 */
int vs_check_self_get(void);

#ifdef __cplusplus
}
#endif
#endif /* __VEHICLE_SERVICES_H__ */
