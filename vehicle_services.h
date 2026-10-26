#ifndef __VEHICLE_SERVICES_H__
#define __VEHICLE_SERVICES_H__

/**
 * @file vehicle_services.h
 * @brief 车机服务层 —— 应用侧唯一的中间件门面（facade）
 *
 * 本层是 application 与中间件(lib_mw)之间唯一的交互边界：application
 * 不直接引用任何 <mw/xxx.h>，中间件引导、数据订阅、读写全部封装在此，
 * 将中间件数据交互隔离在 vehicle_services 内部。
 *
 * 职责：
 *   - 引导中间件：vs_init() 内部调用 mw_init()，拉起 osal/定时器/条件模块
 *     （如 CAN 收发线程、看门狗等），应用无需关心；
 *   - 数据订阅/映射：注册 vehicle_param 变更回调并转发给 UI 订阅者；
 *   - 稳定访问接口：vs_get/vs_set 封装车辆数据读写，UI 只依赖本层。
 *
 * 用法（进程入口，仅此一处）：
 *   vs_init();                              // 引导中间件 + 注册 vehicle_param 回调
 *   int32_t spd = vs_signal_get(VS_SIGNAL_SPEED);  // 按强类型信号读当前值
 *   vs_subscribe(on_change);                // 变更推送（回调线程上下文，只存值）
 *   vs_set(id, value);                      // 按原 ID 写回
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include <time.h>

/** UI 侧可见的车辆信号 ID。与中间件 veh_data_e 解耦，映射在服务层内部完成。 */
typedef enum {
    VS_SIGNAL_SPEED = 0,
    VS_SIGNAL_RPM,
    VS_SIGNAL_GEAR,
    VS_SIGNAL_POWER,
    VS_SIGNAL_BATTERY,
    VS_SIGNAL_COUNT,
} vs_signal_e;

/** UI 侧变更回调。注意：在 vehicle_param 回调线程上下文执行，须快速返回，
 *  只做存值/置脏，禁止 UI 操作、阻塞或注销本回调。 */
typedef void (*vs_change_cb_t)(vs_signal_e id, int32_t value);

/** 初始化：引导中间件(mw_init，仅首次)并注册 vehicle_param 变更回调。
 *  幂等。返回 0=成功，-1=中间件启动失败。
 *  调试：环境变量 HCN_VS_MOCK=1 时改为启动 mock 车辆信号源（默认关闭）；
 *  mock 只覆盖 VS_SIGNAL_*，其它中间件服务仍正常初始化。 */
int vs_init(void);

/** 注销：释放回调（可重复调用）。 */
void vs_deinit(void);

/** 读取中间件当前车辆数据。 */
int32_t vs_get(int id);

/* Typed accessor for signals exposed through vs_signal_e.
 * Mock 开启时返回 mock 快照，否则读中间件当前值。 */
int32_t vs_signal_get(vs_signal_e id);

/** 写中间件车辆数据，值变化时触发 change 派发。 */
void vs_set(int id, int32_t value);

/* Register / replace the single vehicle-signal subscriber. NULL == unsubscribe. */
int vs_subscribe(vs_change_cb_t cb);

/* Remove the vehicle-signal subscriber. Idempotent. */
void vs_unsubscribe(void);

/* ==================== BT 域门面（兼容接口） ====================
 * 蓝牙实现位于 application/adapters/bt，应用侧直接使用 bt_app_*。
 * 本组 vs_bt_* 为兼容接口，统一返回 VS_BT_ERR_NOTINIT；
 * 本层不 include 任何中间件头，也不持有蓝牙适配层状态。
 * ========================================================================= */

/** BT 域错误码（门面语义，不映射到具体底层实现） */
enum {
    VS_BT_OK          = 0,   /**< 成功 */
    VS_BT_ERR         = -1,  /**< 未分类错误 */
    VS_BT_ERR_ARGS    = -2,  /**< 参数非法 */
    VS_BT_ERR_NOTINIT = -3,  /**< 未 vs_bt_init */
    VS_BT_ERR_SWITCH  = -4,  /**< 用户蓝牙开关关闭 */
    VS_BT_ERR_DRIVING = -5,  /**< 车速超安全门限（行车限制） */
    VS_BT_ERR_NODEV   = -6,  /**< 设备不存在 */
    VS_BT_ERR_FULL    = -7,  /**< 设备表满 */
    VS_BT_ERR_REPEAT  = -8,  /**< 地址已存在 */
    VS_BT_ERR_TIMEOUT = -9,  /**< 等待超时（scan_wait 等） */
};

/** BT 服务初始化（幂等）。启动关键路径勿调；UI 首帧后按需调用 */
int vs_bt_init(void);

/** 启动后台扫描（duration_ms 内每 300ms 模拟发现一台设备）。立即返回 */
int vs_bt_scan_start(int duration_ms);

/** 等待扫描完成（一次性）。返回 >=0 发现设备数；VS_BT_ERR_TIMEOUT=超时可重试 */
int vs_bt_scan_wait(int timeout_ms);

/** 取消扫描并等待线程退出（幂等）。返回已发现设备数 */
int vs_bt_scan_cancel(void);

/** 启动自动重连服务（幂等重入=重定目标地址并立即唤醒） */
int vs_bt_reconnect_start(const char *addr);

/** 停止自动重连服务（幂等） */
int vs_bt_reconnect_stop(void);

/** BT 适配层自检（8 项；含线程/定时器启停，调试用，勿在启动路径调用） */
int vs_bt_selftest(void);

/* ==================== 存储插拔门面(封装 lib_mw 的 msg_manage) ====================
 * 边界原则同 vs_bt_*：application 只见 vs_storage_*，不 include <mw/msg_manage.h>。
 * 回调在 msg_manage 的 poll 线程上下文执行，必须秒返(只读值/发消息)，
 * 禁止在其中阻塞或做重活。event 取 VS_STORAGE_*，media_type 取 VS_STORAGE_MEDIA_*。
 * ============================================================================= */
enum {
    VS_STORAGE_UNMOUNTED = 0,
    VS_STORAGE_MOUNTED   = 1,
};
enum {
    VS_STORAGE_MEDIA_UNKNOWN = 0,
    VS_STORAGE_MEDIA_SD      = 1,
    VS_STORAGE_MEDIA_USB     = 2,
};
typedef void (*vs_storage_cb_t)(int event,
                                const char* device,
                                const char* mount_point,
                                const char* fs_type,
                                int media_type);

/* 当前挂载快照(纯数据，不依赖 <mw/msg_manage.h>，供 UI 直接用) */
typedef struct {
    char device[64];
    char mount_point[128];
    char fs_type[16];
    int  media_type;   /* VS_STORAGE_MEDIA_* */
} vs_storage_info_t;
/** 查询当前挂载快照(拷贝到 out)。返回条目数(<=cap)；-1=参数错 */
int vs_storage_get_mounts(vs_storage_info_t* out, int cap);

/* ==================== ARM2 核间通信门面(封装 module/dualarm) ====================
 * 边界原则同 vs_bt_*: application 只见 vs_arm2_*, 不 include <mw/dualarm.h>。
 * 回调在 dualarm parse 线程上下文执行, 必须秒返(只读值/发消息), 禁止阻塞。
 * send 全通; receive 默认不接收(MW_ARM2_COM_RX_MODULE=0xFF), 回调不触发。
 * ============================================================================= */
typedef void (*vs_arm2_cb_t)(uint32_t module, uint32_t msg_id,
                            uint32_t p2, uint32_t p3, uint32_t p4);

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
int vs_arm2_send(uint32_t module, uint32_t msg_id,
                 uint32_t p2, uint32_t p3, uint32_t p4);

/** 订阅 ARM2->SoC 上报消息(单订阅者; 建议在 vs_arm2_init 后设)。
 *  receive 默认不接收, 回调不会被触发。返回 0=成功 */
int vs_arm2_subscribe(vs_arm2_cb_t cb);

/** 运行统计(跨 init/deinit 累计, out=NULL 返回 -1) */
int vs_arm2_get_stats(vs_arm2_stats_t* out);

/* ==================== User parameters (module/set_param) ==================== */
bool vs_usr_param_ready(void);
bool vs_usr_param_get(int id, void* param);
bool vs_usr_param_set(int id, void* param);

/* ==================== Backlight (module/backlight) ==================== */
/* No-op when the board does not enable backlight PWM. */
void vs_backlight_set(int level);

/* ==================== SoC version (common/utils) ==================== */
const char* vs_soc_version(void);

/* ==================== Key events (module/key_module) ==================== */
typedef void (*vs_key_cb_t)(uint8_t event);
int vs_key_cb_set(vs_key_cb_t cb);

/* ==================== Device state (module/dev_state) ==================== */
void vs_boot_anim_set(int state);
int  vs_boot_anim_get(void);
void vs_check_self_set(int state);
int  vs_check_self_get(void);

/* ==================== Radio (module/radio) ====================
 * Frequencies are in KHz. Band encoding is (band << 8) | index.
 * ============================================================ */
enum {
    VS_RADIO_AREA_USA = 0,
    VS_RADIO_AREA_EUROPE,
    VS_RADIO_AREA_LATIN,
    VS_RADIO_AREA_OIRT,
    VS_RADIO_AREA_CHINA,
    VS_RADIO_AREA_JAPAN,
    VS_RADIO_AREA_AUSTRALIA,
    VS_RADIO_AREA_LATIN2,
    VS_RADIO_AREA_NUM,
};
enum {
    VS_RADIO_BAND_FM1 = 0x0000,
    VS_RADIO_BAND_FM2 = 0x0001,
    VS_RADIO_BAND_FM3 = 0x0002,
    VS_RADIO_BAND_FM4 = 0x0003,
    VS_RADIO_BAND_AM1 = 0x0100,
    VS_RADIO_BAND_AM2 = 0x0101,
    VS_RADIO_BAND_AM3 = 0x0102,
    VS_RADIO_BAND_AM4 = 0x0103,
};
#define VS_RADIO_BAND_TYPE(b)   (((b) >> 8) & 0xff)
#define VS_RADIO_BAND_INDEX(b)  ((b) & 0xff)
#define VS_RADIO_BAND_IS_FM(b)  (VS_RADIO_BAND_TYPE(b) == 0)
#define VS_RADIO_BAND_FM_COUNT  4
#define VS_RADIO_BAND_AM_COUNT  4
#define VS_RADIO_BAND_COUNT     8

enum {
    VS_RADIO_SCAN_AS     = 1,
    VS_RADIO_SCAN_PLAY   = 2,
    VS_RADIO_SCAN_UP     = 3,
    VS_RADIO_SCAN_DOWN   = 4,
    VS_RADIO_SCAN_PRESET = 5,
    VS_RADIO_SCAN_RDS    = 6,
};
enum {
    VS_RADIO_ICON_TP  = 0x01,
    VS_RADIO_ICON_TA  = 0x02,
    VS_RADIO_ICON_RDS = 0x04,
};
#define VS_RADIO_PS_MAX 8
#define VS_RADIO_RT_MAX 64

typedef struct {
    int  freq;
    int  scan_type;
    bool stereo;
    bool local;
    bool mute;
    int  level;
    int  region;
    int  band;
    int  indexof;
    char ps[VS_RADIO_PS_MAX + 1];
    char rt[VS_RADIO_RT_MAX + 1];
    int  pty;
    int  rds_state;
} vs_radio_info_t;

int  vs_radio_init(int region);
void vs_radio_deinit(void);
void vs_radio_get_info(vs_radio_info_t* out);
int  vs_radio_get_band(void);
int  vs_radio_get_preset(int band, int* out, int max);
bool vs_radio_is_scanning(void);
int  vs_radio_set_mute(bool mute);
int  vs_radio_set_local(bool local);
int  vs_radio_prev(void);
int  vs_radio_next(void);
int  vs_radio_step_up(void);
int  vs_radio_step_down(void);
int  vs_radio_scan(int type);
int  vs_radio_scan_as(int count);
int  vs_radio_scan_stop(void);
void vs_radio_preset_play(int seconds);
void vs_radio_preset_stop(void);
void vs_radio_set_uiband_freq(int band, int index, int freq_khz);
int  vs_radio_set_band_restore(int band);

/* ==================== DVR (module/dvr) ==================== */
enum {
    VS_DVR_FMT_RGBA8888 = 0,
    VS_DVR_FMT_RGB888   = 1,
};
enum {
    VS_DVR_MODE_F_VIDEO = 0,
    VS_DVR_MODE_R_VIDEO = 1,
    VS_DVR_MODE_F_PHOTO = 2,
    VS_DVR_MODE_R_PHOTO = 3,
    VS_DVR_MODE_NUM     = 4,
};
enum {
    VS_DVR_VIEW_FRONT = 0,
    VS_DVR_VIEW_REAR  = 1,
};
enum {
    VS_DVR_STS_SD      = 0x01,
    VS_DVR_STS_REC     = 0x02,
    VS_DVR_STS_LOCK    = 0x04,
    VS_DVR_STS_SD_ERR  = 0x08,
    VS_DVR_STS_SD_FULL = 0x10,
    VS_DVR_STS_MIC     = 0x20,
};
#define VS_DVR_FILE_NAME_MAX 15
#define VS_DVR_FILELIST_MAX  64

typedef struct {
    char     name[VS_DVR_FILE_NAME_MAX + 1];
    uint16_t file_no;
    uint16_t year;
    uint16_t mon, day, hour, min, sec;
    bool     locked;
} vs_dvr_file_t;

typedef struct {
    bool     online;
    bool     running;
    int      view_mode;
    int      sd, rec, lock, sd_full, sd_err, mic;
    bool     list_ready;
    uint16_t file_count[VS_DVR_MODE_NUM];
    uint32_t frame_seq;
    uint32_t decode_ok;
    uint32_t decode_fail;
    uint32_t bad_frames;
    char     version[32];
    int      loop_min;
} vs_dvr_status_t;

int  vs_dvr_detect(void);
bool vs_dvr_is_active(void);
int  vs_dvr_init(void);
void vs_dvr_deinit(void);
int  vs_dvr_set_preview(int x, int y, int w, int h, int fmt);
int  vs_dvr_start(void);
int  vs_dvr_stop(void);
int  vs_dvr_set_preview_visible(int on);
int  vs_dvr_get_preview_rgba(uint8_t* dst, uint32_t stride, uint32_t w, uint32_t h);
uint32_t vs_dvr_get_frame_seq(void);
int  vs_dvr_snapshot(const char* path);
int  vs_dvr_record_start(const char* path);
int  vs_dvr_record_stop(void);
int  vs_dvr_view_switch(int mode);
int  vs_dvr_get_view_mode(void);
int  vs_dvr_req_id(void);
int  vs_dvr_get_id(char* out, uint32_t size);
int  vs_dvr_req_status(void);
void vs_dvr_get_status(vs_dvr_status_t* out);
int  vs_dvr_get_list(int mode);
bool vs_dvr_is_filelist_ready(void);
void vs_dvr_clear_skip_jpeg(void);
int  vs_dvr_get_file_count(int mode);
int  vs_dvr_get_file(int mode, uint16_t index, vs_dvr_file_t* out);
int  vs_dvr_pb_start(int mode, uint16_t index);
int  vs_dvr_pb_pause(void);
int  vs_dvr_pb_stop(void);
int  vs_dvr_pb_ff(void);
int  vs_dvr_pb_fb(void);
int  vs_dvr_set_loop_time(uint8_t min);
int  vs_dvr_format(void);
int  vs_dvr_restore_default(void);
int  vs_dvr_set_mic(uint8_t onoff);
int  vs_dvr_set_stamp(uint8_t onoff);
int  vs_dvr_del_file(int mode, uint16_t index);
int  vs_dvr_set_time(const struct tm* t);
int  vs_dvr_get_tf_capacity(uint32_t* used_mb, uint32_t* total_mb);

#ifdef __cplusplus
}
#endif
#endif /* __VEHICLE_SERVICES_H__ */
