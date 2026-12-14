#ifndef VS_DVR_H
#define VS_DVR_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== DVR (module/dvr) ==================== */
enum {
    VS_DVR_FMT_RGBA8888 = 0,
    VS_DVR_FMT_RGB888 = 1,
};
enum {
    VS_DVR_MODE_F_VIDEO = 0,
    VS_DVR_MODE_R_VIDEO = 1,
    VS_DVR_MODE_F_PHOTO = 2,
    VS_DVR_MODE_R_PHOTO = 3,
    VS_DVR_MODE_NUM = 4,
};
enum {
    VS_DVR_VIEW_FRONT = 0,
    VS_DVR_VIEW_REAR = 1,
};
enum {
    VS_DVR_STS_SD = 0x01,
    VS_DVR_STS_REC = 0x02,
    VS_DVR_STS_LOCK = 0x04,
    VS_DVR_STS_SD_ERR = 0x08,
    VS_DVR_STS_SD_FULL = 0x10,
    VS_DVR_STS_MIC = 0x20,
};
#define VS_DVR_FILE_NAME_MAX 15
#define VS_DVR_FILELIST_MAX 64

typedef struct {
    char name[VS_DVR_FILE_NAME_MAX + 1];
    uint16_t file_no;
    uint16_t year;
    uint16_t mon, day, hour, min, sec;
    bool locked;
} vs_dvr_file_t;

typedef struct {
    bool online;
    bool running;
    int view_mode;
    int sd, rec, lock, sd_full, sd_err, mic;
    bool list_ready;
    uint16_t file_count[VS_DVR_MODE_NUM];
    uint32_t frame_seq;
    uint32_t decode_ok;
    uint32_t decode_fail;
    uint32_t bad_frames;
    char version[32];
    int loop_min;
} vs_dvr_status_t;

enum {
    VS_DVR_CHANGED_STATUS = 1u,
    VS_DVR_CHANGED_LIST = 2u,
    VS_DVR_CHANGED_FRAME = 4u
};
/** 消费线程订阅句柄；0 表示未持有，最多同时 8 个消费者。 */
typedef uint32_t vs_dvr_subscription_t;
/** 回调仅由唯一消费线程的 vs_events_dispatch 执行，changes 为合并位掩码。
 * changes=0 为一次性到期；回调内可退订/重订，不可重入派发。 */
typedef void (*vs_dvr_changed_cb_t)(unsigned changes, void *context);
/** cb/out 非空；成功 0 并写独立句柄，失败不修改 out，容量满 -ENOSPC。
 * 不同步补发通知；成功后可 read_snapshot 读取当前缓存。context 借用至退订返回。 */
int vs_dvr_subscribe(vs_dvr_changed_cb_t callback, void *context, vs_dvr_subscription_t *out);
/** 消费线程取消本句柄；最后订阅解除底层通知并清理到期任务。
 * 成功 0，无效参数 -EINVAL，不存在 -ENOENT，不影响其他消费者。 */
int vs_dvr_unsubscribe(vs_dvr_subscription_t subscription);
/** 任意线程复制服务缓存；无 I/O。输出归调用方，首次生产通知前为全零快照。 */
void vs_dvr_read_snapshot(vs_dvr_status_t *status,
                          vs_dvr_file_t files[VS_DVR_MODE_NUM][VS_DVR_FILELIST_MAX], int *mode);

/** 检测 DVR，返回值沿用底层，不能当作统一布尔错误码。 */
int vs_dvr_detect(void);

/** 查询底层 DVR 是否处于活动状态。 */
bool vs_dvr_is_active(void);

/** 初始化 DVR 服务，返回底层结果。 */
int vs_dvr_init(void);

/** 释放 DVR 服务；调用方应先停止预览、回放与录制操作。 */
void vs_dvr_deinit(void);

/** 设置预览矩形（像素）与 VS_DVR_FMT_* 格式；返回底层结果。 */
int vs_dvr_set_preview(int x, int y, int w, int h, int fmt);

/** 启动 DVR 预览，返回底层结果。 */
int vs_dvr_start(void);

/** 停止 DVR 预览，返回底层结果。 */
int vs_dvr_stop(void);

/** 控制预览层显示，on 为底层开关值；不改变 UI 对象层级。 */
int vs_dvr_set_preview_visible(int on);

/** 复制预览帧到 dst；stride 为每行字节数，调用方须提供足够缓冲区。 */
int vs_dvr_get_preview_rgba(uint8_t *dst, uint32_t stride, uint32_t w, uint32_t h);

/** 读取预览帧序号，供调用方判断画面是否更新。 */
uint32_t vs_dvr_get_frame_seq(void);

/** 请求截图到 path，路径有效期和完成时机沿用底层约定。 */
int vs_dvr_snapshot(const char *path);

/** 请求开始录制到 path，返回底层结果。 */
int vs_dvr_record_start(const char *path);

/** 请求停止录制，返回底层结果。 */
int vs_dvr_record_stop(void);

/** 切换 VS_DVR_VIEW_FRONT/REAR 视角，返回底层结果。 */
int vs_dvr_view_switch(int mode);

/** 读取当前 DVR 视角。 */
int vs_dvr_get_view_mode(void);

/** 请求刷新设备标识；标识读取使用 vs_dvr_get_id。 */
int vs_dvr_req_id(void);

/** 复制设备标识到 out，size 是缓冲区字节数，返回底层结果。 */
int vs_dvr_get_id(char *out, uint32_t size);

/** 请求刷新 DVR 状态；快照读取使用 vs_dvr_get_status。 */
int vs_dvr_req_status(void);

/** 复制 DVR 状态快照；NULL 无操作，不在本接口发起状态请求。 */
void vs_dvr_get_status(vs_dvr_status_t *out);

/** 请求刷新指定 VS_DVR_MODE_* 文件列表，返回底层结果。 */
int vs_dvr_get_list(int mode);

/** 查询底层文件列表是否就绪，读取列表前应先检查。 */
bool vs_dvr_is_filelist_ready(void);

/** 清除底层跳过 JPEG 的标记，供文件列表/预览流程使用。 */
void vs_dvr_clear_skip_jpeg(void);

/** 读取指定 VS_DVR_MODE_* 列表的文件数量。 */
int vs_dvr_get_file_count(int mode);

/** 复制指定列表索引的文件信息到 out；空输出返回 -1，其余错误透传。 */
int vs_dvr_get_file(int mode, uint16_t index, vs_dvr_file_t *out);

/** 按列表模式与文件索引开始回放，返回底层结果。 */
int vs_dvr_pb_start(int mode, uint16_t index);

/** 暂停底层回放，返回底层结果。 */
int vs_dvr_pb_pause(void);

/** 停止底层回放，返回底层结果。 */
int vs_dvr_pb_stop(void);

/** 请求回放快进，返回底层结果。 */
int vs_dvr_pb_ff(void);

/** 请求回放快退，返回底层结果。 */
int vs_dvr_pb_fb(void);

/** 设置循环录制时长（分钟）；有效取值由底层限定。 */
int vs_dvr_set_loop_time(uint8_t min);

/** 请求格式化 DVR 存储卡，属于破坏性操作，UI 应先确认。 */
int vs_dvr_format(void);

/** 请求 DVR 恢复默认配置，返回底层结果。 */
int vs_dvr_restore_default(void);

/** 设置 DVR 录音开关，onoff 沿用底层编码。 */
int vs_dvr_set_mic(uint8_t onoff);

/** 设置 DVR 时间水印开关，onoff 沿用底层编码。 */
int vs_dvr_set_stamp(uint8_t onoff);

/** 删除指定列表索引的文件，返回底层结果；UI 应先确认。 */
int vs_dvr_del_file(int mode, uint16_t index);

/** 将 t 指定的时间下发 DVR，字段遵循 struct tm 约定。 */
int vs_dvr_set_time(const struct tm *t);

/** 读取 TF 卡已用与总容量（MB）到两个输出，返回底层结果。 */
int vs_dvr_get_tf_capacity(uint32_t *used_mb, uint32_t *total_mb);

#ifdef __cplusplus
}
#endif

#endif /* VS_DVR_H */
