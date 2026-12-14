#ifndef VS_BT_H
#define VS_BT_H
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define VS_BT_DEVICE_MAX 16
#define VS_BT_LOCAL_NAME_MAX_BYTES 248
#define VS_BT_LOCAL_NAME_TEXT_LEN (VS_BT_LOCAL_NAME_MAX_BYTES + 1)
/** 蓝牙服务契约只传递值；字符串是定长 UTF-8 缓冲，快照由调用者持有。
 * 所有访问均在应用消费线程串行调用。命令成功仅代表转交后端，不保证异步完成；
 * 真实结果通过后续快照观察，SDK 不返回结果的命令不会伪造完成状态。 */
/** 通话生命周期状态，值由平台桥显式核对旧 SDK 编码。 */
typedef enum vs_bt_call_state_t {
    VS_BT_CALL_STATE_IDLE = 0,
    VS_BT_CALL_STATE_INCOMING,
    VS_BT_CALL_STATE_OUTGOING,
    VS_BT_CALL_STATE_ALERTING,
    VS_BT_CALL_STATE_SPEAKING,
    VS_BT_CALL_STATE_HELD,
    VS_BT_CALL_STATE_WAITING,
    VS_BT_CALL_STATE_MULTI
} vs_bt_call_state_t;

/** 铃声来源；是否已确定需同时读取 ringtone_type_known。 */
typedef enum vs_bt_ringtone_type_t {
    VS_BT_RINGTONE_TYPE_LOCAL = 0,
    VS_BT_RINGTONE_TYPE_INBAND
} vs_bt_ringtone_type_t;

typedef enum vs_bt_call_action_t {
    VS_BT_CALL_ACTION_HOLD = 0,
    VS_BT_CALL_ACTION_SWITCH,
    VS_BT_CALL_ACTION_MERGE,
    VS_BT_CALL_ACTION_TERMINATE_AND_ACCEPT
} vs_bt_call_action_t;

typedef enum vs_bt_call_record_type_t {
    VS_BT_CALL_RECORD_ALL = 0,
    VS_BT_CALL_RECORD_INCOMING,
    VS_BT_CALL_RECORD_OUTGOING,
    VS_BT_CALL_RECORD_MISSED
} vs_bt_call_record_type_t;

typedef enum vs_bt_pbap_state_t {
    VS_BT_PBAP_STATE_IDLE = 0,
    VS_BT_PBAP_STATE_DOWNLOADING,
    VS_BT_PBAP_STATE_FINISHED,
    VS_BT_PBAP_STATE_STOPPED,
    VS_BT_PBAP_STATE_ERROR
} vs_bt_pbap_state_t;

typedef enum vs_bt_download_type_t {
    VS_BT_PBAP_DOWNLOAD_NONE = 0,
    VS_BT_PBAP_DOWNLOAD_PHONEBOOK,
    VS_BT_PBAP_DOWNLOAD_CALL_RECORDS
} vs_bt_download_type_t;

/** 服务值对象；数组及文本随结构体复制，不向调用方借出后端内部指针。 */
typedef struct vs_bt_contact_t {
    char name[96];
    char number[64];
} vs_bt_contact_t;

/** 服务值对象；数组及文本随结构体复制，不向调用方借出后端内部指针。 */
typedef struct vs_bt_call_record_t {
    char name[96];
    char number[64];
    char time[32];
    vs_bt_call_record_type_t type;
} vs_bt_call_record_t;

/** 服务值对象；数组及文本随结构体复制，不向调用方借出后端内部指针。 */
typedef struct vs_bt_snapshot_t {
    bool power_on;
    bool scanning;
    bool phone_connected;
    bool a2dp_connected;  /**< 音频流通道连接，不代表当前正在播放。 */
    bool avrcp_connected; /**< 媒体控制通道连接，与 A2DP 分别就绪。 */
    bool in_call;
    bool auto_connect;
    bool call_audio_in_phone;
    bool ringtone_requested;
    bool ringtone_type_known;
    vs_bt_call_state_t call_state;
    vs_bt_ringtone_type_t ringtone_type;
    vs_bt_pbap_state_t pbap_state;
    vs_bt_download_type_t pbap_download_type;
    size_t paired_count;
    size_t available_count;
    size_t phonebook_count;
    size_t phonebook_filtered_count; /**< 当前搜索条件下的联系人数量。 */
    size_t call_record_count;
    unsigned int device_version; /**< 设备列表变更版本，用于页面增量刷新。 */
    unsigned int phonebook_version;
    unsigned int call_record_version;
    int pbap_current_index; /**< 保留 SDK 下载进度索引，不能作为联系人数组索引。 */
    int pbap_total_count;
    char paired_devices[VS_BT_DEVICE_MAX][96];
    char available_devices[VS_BT_DEVICE_MAX][96];
    char paired_addresses[VS_BT_DEVICE_MAX][96];
    char available_addresses[VS_BT_DEVICE_MAX][96];
    char connected_address[96];
    char latest_address[96];
    char active_number[64];
    char active_contact_name[96];
    char local_name[VS_BT_LOCAL_NAME_TEXT_LEN];
    char pairing_pin[20];
    char status[128];
} vs_bt_snapshot_t;

/** 提交异步初始化，路径可为 NULL 使用既有默认值；后端负责复制路径。
 * 返回 0 表示已提交，未装配返回 -ENODEV。重复初始化由后端保证幂等。 */
int vs_bt_start(const char *config_path);
/** 查询异步初始化是否完成；没有后端时返回 false。 */
bool vs_bt_is_ready(void);
/** 复制连接、通话和 PBAP 快照。成功返回 0；未就绪 -EAGAIN，空输出 -EINVAL。
 * 失败不修改输出；列表数量不超过 VS_BT_DEVICE_MAX，索引从 0 起。 */
int vs_bt_get_snapshot(vs_bt_snapshot_t *out);
/** 设置蓝牙电源。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_set_power(bool enabled);
/** 请求开始设备发现。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_start_scan(void);
/** 停止设备发现。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_stop_scan(void);
/** 配对指定地址的设备。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_pair_device(const char *address);
/** 删除指定地址的配对记录。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_remove_device(const char *address);
/** 连接指定地址的手机。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_connect_phone(const char *address);
/** 断开指定地址的手机。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_disconnect_phone(const char *address);
/** 拨打非空号码。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_dial(const char *number);
/** 重拨。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_redial(void);
/** 接听当前来电。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_accept_call(void);
/** 挂断当前通话。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_hangup_call(void);
/** 执行保持、切换、合并等通话动作。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_hold_call(vs_bt_call_action_t action);
/** 切换通话音频；true 为手机侧。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_switch_call_audio(bool phone_audio);
/** 请求下载电话簿。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_download_phonebook(void);
/** 请求下载通话记录。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_download_call_records(void);
/** 中止当前 PBAP 下载。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_abort_pbap_download(void);
/** 发送非空 DTMF 字符串。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_send_dtmf(const char *code);
/** 设置电话簿搜索词；空串表示全部。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_search_phonebook(const char *keyword);
/** 设置通话记录过滤条件。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_filter_call_records(vs_bt_call_record_type_t type);
/** 设置自动连接。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_set_auto_connect(bool enabled);
/** 设置本机 UTF-8 名称；最多 248 字节。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_set_local_name(const char *name);
/** 设置非空配对 PIN；最多 19 字节。返回 0 表示请求已转交；非法参数 -EINVAL、未就绪 -EAGAIN、无后端 -ENODEV。 */
int vs_bt_set_pairing_pin(const char *pin);
/** 复制第 index 个联系人；超出当前过滤列表或失败返回 false，不修改 out。 */
bool vs_bt_get_contact(size_t index, vs_bt_contact_t *out);
/** 按过滤条件复制第 index 个通话记录；失败不修改 out。 */
bool vs_bt_get_call_record(size_t index, vs_bt_call_record_type_t filter, vs_bt_call_record_t *out);
/** 将 UTF-8 设备名裁剪为单行显示前缀；缓冲由调用者持有，失败返回 false。 */
bool vs_bt_name_display_copy(char *dst, size_t capacity, const char *src);
enum { VS_BT_EVENT_STATE = 1u, VS_BT_EVENT_OPEN_REQUEST = 2u, VS_BT_EVENT_HOME_REQUEST = 4u };
typedef void (*vs_bt_callback_t)(unsigned events, void *user);
/** 最多 8 个独立订阅；返回正句柄，空回调 -EINVAL，容量不足 -ENOSPC。
 * 回调在 poll 消费线程执行，可注销订阅，禁止重入 poll 或销毁服务。user 为借用指针。 */
int vs_bt_subscribe(vs_bt_callback_t callback, void *user);
/** 注销正句柄；无匹配句柄时无操作。 */
void vs_bt_unsubscribe(int handle);
/** 消费 SDK 队列并发布状态差异/导航请求；通知可合并，不是不可丢失消息总线。 */
void vs_bt_poll(void);
/** 在页面及焦点桥销毁后调用；清理订阅并停止后端，消费线程调用。 */
void vs_bt_deinit(void);
#ifdef __cplusplus
}
#endif
#endif
