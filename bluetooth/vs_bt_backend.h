#ifndef VS_BT_BACKEND_H
#define VS_BT_BACKEND_H
#include "vs_bt.h"
/** 仅平台装配使用；所有函数在消费线程调用，注册时复制表。
 * start 提交异步启动；snapshot/get_contact/get_call_record 必须写入调用者缓冲。
 * 命令为 void 的既有 SDK 仅能确认已提交，不能确认设备操作完成。 */
typedef struct {
    int (*start)(const char *path);
    bool (*is_ready)(void);
    void (*poll)(void);
    void (*deinit)(void);
    void (*snapshot)(vs_bt_snapshot_t *out);
    void (*set_power)(bool enabled);
    void (*start_scan)(void);
    void (*stop_scan)(void);
    void (*pair_device)(const char *address);
    void (*remove_device)(const char *address);
    void (*connect_phone)(const char *address);
    void (*disconnect_phone)(const char *address);
    void (*dial)(const char *number);
    void (*redial)(void);
    void (*accept_call)(void);
    void (*hangup_call)(void);
    void (*hold_call)(vs_bt_call_action_t action);
    void (*switch_call_audio)(bool phone_audio);
    void (*download_phonebook)(void);
    void (*download_call_records)(void);
    void (*abort_pbap_download)(void);
    void (*send_dtmf)(const char *code);
    void (*search_phonebook)(const char *keyword);
    void (*filter_call_records)(vs_bt_call_record_type_t type);
    void (*set_auto_connect)(bool enabled);
    void (*set_local_name)(const char *name);
    void (*set_pairing_pin)(const char *pin);
    bool (*get_contact)(size_t index, vs_bt_contact_t *out);
    bool (*get_call_record)(size_t index, vs_bt_call_record_type_t type, vs_bt_call_record_t *out);
    bool (*name_display_copy)(char *dst, size_t capacity, const char *src);
} vs_bt_backend_t;
/** 注册完整表，返回 0；非法/不完整表 -EINVAL，重复注册 -EALREADY。 */
int vs_bt_backend_register(const vs_bt_backend_t *backend);
/** 后端消费事件时上报请求；仅在消费线程调用，合并到下一次 poll 通知。 */
void vs_bt_backend_notify(unsigned events);
#endif
