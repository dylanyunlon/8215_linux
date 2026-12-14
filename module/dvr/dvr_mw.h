/**
 * @file dvr_mw.h
 * @brief BD USB-DVR(elene) 中间件公共接口 —— 取流 / 预览 / 命令 / 状态 / 文件列表
 *
 * 设备形态：USB Mass-Storage 伪装，视频流与命令回复都写在挂载点下的虚拟大文件
 * `elene`(约 900MB) 里；读 elene 得到 `0xAA55` 命令帧或 JPEG 预览帧，写 512 字节
 * 控制帧到 elene 发命令。协议常量与结构定义见本文件。
 *
 * 本模块只依赖 OSAL 与 hal_dvr，不依赖任何 UI 框架类型。
 *
 * 裁剪：全部函数受 dev_config.h 的 MW_DVR_ENABLE 裁剪。=1 走真实实现(链 lib_mw.a)，
 *       =0 退化为本头文件内的 static inline 空转桩(调用点无需 #if 包裹)。
 *       类型/枚举/宏/状态位**不裁剪**，始终可见 —— vehicle_services 的 vs_dvr_*
 *       门面据此做字段级快照转换。
 *
 * 线程模型：dvr_init() 后模块内部起两个线程——
 *   reader 线程：独占 elene 的读指针，按 100KB 对齐环形读，解析命令帧/JPEG 帧；
 *                命令发送也由它串行化(命令与读取共用读指针，不能并发)。
 *   decode 线程：从帧队列取完整 JPEG 交给视频 HAL(硬解/软解)上屏。
 * 因此应用侧**不要**直接 read/write elene，只调本接口 + 轮询状态快照。
 *
 * 预览两条路(编译期由 hal/dvr 的 HAL_DVR_HW 二选一)：
 *   HW：directrender AVCodec("video/mjpeg") 硬解，结果直铺 surface overlay，
 *       UI 只出区域/占位，不参与画像素 -> dvr_get_preview_rgba() 返回 -1(无需搬运)。
 *   SW：libjpeg 软解到 RGBA8888/RGB888 后台缓冲 -> UI 调 dvr_get_preview_rgba() 取像素。
 * 两种情况都用 dvr_get_frame_seq() 判断"有没有新帧"。
 */
#ifndef __DVR_MW_H__
#define __DVR_MW_H__

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <time.h>

#include "dev_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ================= 本模块配置（默认值在这里，可外部 -D 覆盖） =================
 * 板级 dev_config.h 只保留总开关 MW_DVR_ENABLE；其余旋钮随模块走，
 * 需要改动时用编译器开关覆盖即可(例: make CFLAGS+='-DDVR_QUEUE_LEN=16')：
 *   DVR_ELENE_NAME      挂载点下的虚拟文件名
 *   DVR_MOUNT_CAND_MAX  自动探测时最多尝试的候选挂载点数
 *   DVR_JPG_BUF_MAX     最近一帧 JPEG 缓冲上限(读取线程覆写)
 *   DVR_QUEUE_LEN       reader->decoder 的 JPEG 帧队列长度(满则丢最旧, 保实时)
 *   DVR_SLOT_VERIFY     槽位写入检测：0=关，1=读完本格后重读比对，2=读前探测下一格
 *   DVR_VERIFY_DELAY_US 仅 DVR_SLOT_VERIFY=1 使用：两次读取之间的间隔(us) */
#ifndef DVR_ELENE_NAME
#define DVR_ELENE_NAME      "elene"        /* 默认 "elene" */
#endif
#ifndef DVR_MOUNT_CAND_MAX
#define DVR_MOUNT_CAND_MAX  8
#endif
#ifndef DVR_JPG_BUF_MAX
#define DVR_JPG_BUF_MAX     (512 * 1024)
#endif
#ifndef DVR_QUEUE_LEN
#define DVR_QUEUE_LEN       8
#endif
/* 槽位写入检测档位：0=关；1=从同一偏移重读并比对；2=读前探测下一格。 */
#ifndef DVR_SLOT_VERIFY
#define DVR_SLOT_VERIFY     1
#endif
/* 仅 DVR_SLOT_VERIFY=1 用: 复核两次读之间的间隔(us), 给固件的写指针一点时间往前推。 */
#ifndef DVR_VERIFY_DELAY_US
#define DVR_VERIFY_DELAY_US 1500
#endif

/* ================= 协议常量（与 BD 固件 all_win_app_dvr.h 对齐，勿改） ================= */
#define DVR_CTRL_HEADER_ID   0xAA55      /* 控制帧头（读写都用这个判命令帧） */
#define DVR_HEADER_LEN       10          /* header_id/cmd_id/cmd_par/data_len/checksum 各2字节 */
#define DVR_CTRL_FRAME_LEN   512         /* 每次写 elene 的字节数（固定 512） */
#define DVR_BLK_SIZE         (100 * 1024)  /* 读取块 = 100KB，粒度与固件对齐 */
#define DVR_SEEK_STEP        (300 * 1024)  /* 环形读步进 = 3×100KB */
#define DVR_BAD_SKIP         (1024 * 1024) /* 坏块跳过距离 */
#define DVR_JPG_OFFSET       17          /* JPEG 从块内偏移 17 起（16+1） */
#define DVR_JPG_MIN          1024        /* 帧头 size 合法下限 */
#define DVR_JPG_MAX          (300 * 1024)/* 帧头 size 合法上限 */
#define DVR_TRANS_BUF_MAX    (60 * 1024) /* 控制帧 trans_buf 容量（SET_TIME 等用） */

/* 文件列表项标志（协议列表里的 idx 高位） */
#define DVR_FILE_JPG_BIT     0x8000      /* 照片 */
#define DVR_FILE_BACK_BIT    0x4000      /* 后摄 */

/* ---- 控制命令 id（BD_CTRL_*；与固件逐一对应） ---- */
#define DVR_CTRL_GET_ID        0x00  /* 取 DVR 版本号 */
#define DVR_CTRL_REC_START     0x01  /* 开始录像（回放模式回到录像也发它） */
#define DVR_CTRL_REC_STOP      0x02  /* 停止录像 */
#define DVR_CTRL_SNAP          0x03  /* 拍照 */
#define DVR_CTRL_SOS           0x04  /* 紧急录像 */
#define DVR_CTRL_GET_LIST      0x05  /* 取文件列表（进回放模式也发；最好先停录） */
#define DVR_CTRL_PB_START      0x06  /* 播放指定 index 的文件（index 来自列表回复） */
#define DVR_CTRL_PB_PAUSE      0x07  /* 回放暂停 */
#define DVR_CTRL_PB_STOP       0x08  /* 回放停止 */
#define DVR_CTRL_GET_STS       0x09  /* 取状态（录像中/MIC/卡状态） */
#define DVR_CTRL_REC_TICK      0x0A  /* 当前录像秒数（暂不使用） */
#define DVR_CTRL_SET_RES       0x0B  /* 录像分辨率 0=1080P 1=720P（一般不可选） */
#define DVR_CTRL_SET_REC_TIME  0x0C  /* 循环录像时长 1/2/3 分钟；发 0 = 查询当前设置 */
#define DVR_CTRL_MIC_ON        0x0D  /* MIC 0=off 1=on */
#define DVR_CTRL_STAMP_ON      0x0E  /* 时间水印 0=off 1=on（预留，默认开） */
#define DVR_CTRL_KEY_ON        0x0F  /* 预留 */
#define DVR_CTRL_OFF_TIME      0x10  /* 预留 */
#define DVR_CTRL_FORMAT        0x11  /* 格式化卡（需先停录） */
#define DVR_CTRL_DEFAULT       0x12  /* 恢复出厂设置（需先停录） */
#define DVR_CTRL_SET_TIME      0x13  /* 设置时间（trans_buf = 年月日时分秒） */
#define DVR_CTRL_DEL_FILE      0x14  /* 删除指定 index 的文件 */
#define DVR_CTRL_LOCK_FILE     0x15  /* 加锁指定 index 的文件 */
#define DVR_CTRL_UNLOCK_FILE   0x16  /* 解锁指定 index 的文件 */
#define DVR_CTRL_TOTAL_TIME    0x17  /* 指定 index 录像文件总时长（回放时用） */
#define DVR_CTRL_WRITE_PAR     0x18  /* 预留 */
#define DVR_CTRL_POWER_OFF     0x19  /* 预留 */
#define DVR_CTRL_GSENSOR       0x1A  /* G-SENSOR 灵敏度（选配） */
#define DVR_CTRL_PARK_DO       0x1B  /* 预留 */
#define DVR_CTRL_GET_VER       0x1D  /* 预留 */
#define DVR_CTRL_PB_FF         0x1E  /* 回放快进（无声音） */
#define DVR_CTRL_PB_FB         0x1F  /* 回放快退（无声音） */
#define DVR_CTRL_GPS_DATA      0x20  /* 同步 GPS 信息到固件 */
#define DVR_CTRL_PCM_DATA      0x21  /* GPS 水印开关 / 回放读音频 */
#define DVR_CTRL_SENSOR_SEL    0x22  /* 多路切换预览 0=前路 1=后路 */
#define DVR_CTRL_ANDROID_VIEW  0x9C  /* 多路切换命令（0..4） */

/* ================= GET_STS 状态位（cmd_par） ================= */
#define DVR_STS_SD        0x01   /* 有 SD 卡 */
#define DVR_STS_REC       0x02   /* 录像中 */
#define DVR_STS_LOCK      0x04   /* 已加锁 */
#define DVR_STS_SD_ERR    0x08   /* SD 卡错误 */
#define DVR_STS_SD_FULL   0x10   /* SD 卡满 */
#define DVR_STS_MIC       0x20   /* MIC 开 */

/* ================= 文件列表 / 回放 / 删除的 mode =================
 * 协议参数：照片 bit15(0x8000)，后摄 bit14(0x4000)。
 *   0=0x0(前摄视频) 1=0x4000(后摄视频) 2=0x8000(前摄照片) 3=0xC000(后摄照片) */
typedef enum {
    DVR_MODE_F_VIDEO = 0,
    DVR_MODE_R_VIDEO = 1,
    DVR_MODE_F_PHOTO = 2,
    DVR_MODE_R_PHOTO = 3,
    DVR_MODE_NUM     = 4,
} dvr_mode_t;

/* mode -> 协议参数 / 解析回 mode，门面与 UI 都只用 dvr_mode_t */
#define DVR_MODE_PARAM(m)  ((((m) & 1) ? DVR_FILE_BACK_BIT : 0) | (((m) >= DVR_MODE_F_PHOTO) ? DVR_FILE_JPG_BIT : 0))

/* ================= 预览像素格式（中间件不依赖 UI 位图类型） ================= */
typedef enum {
    DVR_FMT_RGBA8888 = 0,   /* 4 字节/像素，RGBA 字节序与 LVGL ARGB8888 内存序一致 */
    DVR_FMT_RGB888   = 1,   /* 3 字节/像素 */
} dvr_fmt_t;

/* ================= 文件列表项 ================= */
#define DVR_FILE_NAME_MAX 15    /* "MOVI0001.avi" = 12 字符，留余量 */
#define DVR_FILELIST_MAX  64    /* 单 mode 列表容量（固件列表通常 <= 20） */

typedef struct {
    char     name[DVR_FILE_NAME_MAX + 1]; /* MOVI0001.avi / PICT0001.jpg / LOCK0001.avi */
    uint16_t file_no;                     /* 固件文件号（协议列表 idx），PB_START/DEL_FILE 用 */
    uint16_t year;                        /* 完整年份(如 2026)，已由时间位解出 */
    uint16_t mon, day, hour, min, sec;
    bool     locked;                      /* sec 的最低位 = 加锁标志 */
} dvr_file_t;

/* ================= 状态快照（UI 轮询用；一次拷走，避免多把锁） ================= */
typedef struct {
    bool     online;                      /* 检测到含 elene 的挂载点 */
    bool     running;                     /* 采集/解码线程在跑 */
    int      view_mode;                   /* 0=前摄 1=后摄 */
    int      sd, rec, lock, sd_full, sd_err, mic; /* GET_STS 位，0/1 */
    bool     list_ready;                  /* 文件列表回复已到达（UI 取走前一直为真） */
    uint16_t file_count[DVR_MODE_NUM];    /* 各 mode 的文件数 */
    uint32_t frame_seq;                   /* 产出帧序号，变化即有新帧（预览/重绘用） */
    uint32_t decode_ok;                   /* 解码成功帧数 */
    uint32_t decode_fail;                 /* 解码失败帧数 */
    uint32_t bad_frames;                  /* 丢弃的坏/半截帧数 */
    char     version[32];                 /* GET_ID 回复的版本串 */
    int      loop_min;                    /* 循环录像时长(分钟)，0=未知 */
} dvr_status_t;

enum {
    DVR_CHANGED_STATUS = 1u,
    DVR_CHANGED_LIST = 2u,
    DVR_CHANGED_FRAME = 4u
};
/** 生产通知：任意 reader/decoder 线程调用；不得重入注册或操作 LVGL。
 * context 借用至注销返回；注销等待在途回调完成。 */
typedef void (*dvr_changed_cb_t)(unsigned changes, void *context);

#if MW_DVR_ENABLE

/** UI 线程安装/注销单一订阅；安装时同步通知当前快照。
 * NULL 注销并等待在途通知结束；回调不得重入注册函数。 */
void dvr_set_changed_callback(dvr_changed_cb_t callback, void *context);
/** 锁内复制状态和完整文件桶；调用方提供输出存储，mode 是最后完成的列表模式，-1 表示无。
 * 不执行 I/O，不推进帧；所有输出归调用方，可由任意线程调用。 */
void dvr_copy_snapshot(dvr_status_t *status,
                       dvr_file_t files[DVR_MODE_NUM][DVR_FILELIST_MAX], int *mode);

/* ================= 生命周期 ================= */

/* 探测是否存在含 DVR_ELENE_NAME 的 USB 大容量存储挂载点。1=存在，0=不存在。 */
int  dvr_detect(void);

/* 当前是否已进入 BD 模式（dvr_init 成功且未 deinit）。 */
int  dvr_is_active(void);

/* 自动定位挂载点 -> open(elene, O_RDWR) -> 起 reader/decode 线程。0=成功，负值=失败。 */
int  dvr_init(void);

/* 反初始化：停线程、关设备、释放缓冲（可重复调用）。 */
void dvr_deinit(void);

/* 设定预览目标：屏幕区域 (x,y,w,h) 与像素格式（HW 路径取 w/h 建 surface，
 * SW 路径按该尺寸分配后台缓冲）。0=成功。 */
int  dvr_set_preview(int x, int y, int w, int h, dvr_fmt_t fmt);

/* 开始 / 停止取流（幂等）。 */
int  dvr_start(void);
int  dvr_stop(void);

/* 显示/隐藏预览画面：进设置页/文件列表/弹窗时调 0，回预览子页调 1。
 * 只隐藏独立 overlay 图层(HW)/不贴像素(SW)，**不停止**取流 —— reader 线程还要收发命令
 * (列表/设置都要发命令、收回复)，停了那些页就没反应了。0=成功。 */
int  dvr_set_preview_visible(int on);

/* ================= 取帧 / 预览 ================= */

/* 拷贝"最近一帧完整 JPEG"(SOI..EOI，已按 FFD9 定长裁剪)到 dst。
 * cap 不足则截断并把 out_len 置为实际拷贝长度；out_len 可为 NULL。0=成功。 */
int  dvr_get_frame(uint8_t* dst, uint32_t cap, uint32_t* out_len);

/* SW 路径取像素：把最近一帧按 set_preview 的尺寸/格式解码到 dst(每行 stride 字节)。
 * HW 路径返回 -1（像素已由硬解直铺 overlay，UI 不需要搬运）。0=成功。 */
int  dvr_get_preview_rgba(uint8_t* dst, uint32_t stride, uint32_t w, uint32_t h);

/* 帧序号：每次产出新帧自增。UI 与上次比较不等即"有新帧"。 */
uint32_t dvr_get_frame_seq(void);

/* ================= 抓拍 / 录像 ================= */

/* 抓拍：把最近一帧 JPEG 存到 path(NULL=只发命令不落盘)，并向固件发 SNAP。 */
int  dvr_snapshot(const char* path);
int  dvr_record_start(const char* path);   /* path 预留；录像由固件写它自己的卡 */
int  dvr_record_stop(void);

/* ================= 多路 / 前后摄 ================= */

/* 切预览通道：0=前路，1=后路（会发 SENSOR_SEL 并更新 view_mode）。 */
int  dvr_view_switch(int mode);
/* 当前视图（0=前，1=后），只读缓存，不发命令。 */
int  dvr_get_view_mode(void);

/* ================= 版本 / 状态 ================= */

/* 发 GET_ID 查询版本（回复异步进缓存）。 */
int  dvr_req_id(void);
/* 只读版本缓存（不發命令）；失败返回负值。 */
int  dvr_get_id(char* out, uint32_t size);
/* 发 GET_STS 查询状态（回复异步更新快照）。 */
int  dvr_req_status(void);
/* 拷当前状态快照（out=NULL 直接返回）。 */
void dvr_get_status(dvr_status_t* out);

/* ================= 文件列表 / 回放 ================= */

/* 请求 mode(DVR_MODE_*) 的文件列表；结果异步回，用 dvr_is_filelist_ready 轮询。
 * 列表期间模块会跳过 JPEG 解码以专注收响应。 */
int  dvr_get_list(int mode);

/* 列表回复是否已到（只读，不清标志）。 */
int  dvr_is_filelist_ready(void);

/* UI 取走列表或超时后调用：清除"跳过 JPEG 收响应"状态，
 * 否则 reader 线程会一直只认命令帧、预览停住。 */
void dvr_clear_skip_jpeg(void);

/* mode 的文件数。 */
int  dvr_get_file_count(int mode);

/* 取 mode 下第 index 项（列表位置，非固件号）；成功返回 0 并填 *out。 */
int  dvr_get_file(int mode, uint16_t index, dvr_file_t* out);

/* 回放：mode 同上，index 为**固件文件号**(dvr_file_t.file_no)。 */
int  dvr_pb_start(int mode, uint16_t index);
int  dvr_pb_pause(void);
int  dvr_pb_stop(void);
int  dvr_pb_ff(void);
int  dvr_pb_fb(void);

/* ================= 设置 ================= */

int  dvr_set_loop_time(uint8_t min);   /* 循环录像时长，1/2/3 分钟 */
int  dvr_format(void);                 /* 格式化卡（先停录） */
int  dvr_restore_default(void);        /* 恢复出厂设置（先停录） */
int  dvr_set_mic(uint8_t onoff);
int  dvr_set_stamp(uint8_t onoff);

/* 删除 mode 下固件号 index 的文件。 */
int  dvr_del_file(int mode, uint16_t index);

/* 设置固件时间（本地时间；SET_TIME）。 */
int  dvr_set_time(const struct tm* t);

/* TF 卡容量（协议暂无，返回负值 -> UI 显示 "--"）。 */
int  dvr_get_tf_capacity(uint32_t* used_mb, uint32_t* total_mb);

/* 统计清零（调试用）。 */
void dvr_stats_reset(void);

#else /* MW_DVR_ENABLE=0：空转内联桩，调用点无需 #if 包裹 */

/* 桩期类型/枚举/宏仍完整保留（上方未裁剪），故编译期校验照常通过；
 * 函数退化为静态内联空实现：不打开设备、不建线程，查询返回 0/false、控制返回 -1。 */
static inline void dvr_set_changed_callback(dvr_changed_cb_t callback, void *context)
{
    (void)callback;
    (void)context;
}
static inline void dvr_copy_snapshot(dvr_status_t *status,
                                      dvr_file_t files[DVR_MODE_NUM][DVR_FILELIST_MAX], int *mode)
{
    if (status) {
        *status = (dvr_status_t){0};
    }
    if (files) {
        for (int bucket = 0; bucket < DVR_MODE_NUM; ++bucket) {
            for (int index = 0; index < DVR_FILELIST_MAX; ++index) {
                files[bucket][index] = (dvr_file_t){0};
            }
        }
    }
    if (mode) {
        *mode = -1;
    }
}
static inline int  dvr_detect(void) { return 0; }
static inline int  dvr_is_active(void) { return 0; }
static inline int  dvr_init(void) { return -1; }
static inline void dvr_deinit(void) {}
static inline int  dvr_set_preview(int x, int y, int w, int h, dvr_fmt_t f) {
    (void)x; (void)y; (void)w; (void)h; (void)f; return -1;
}
static inline int  dvr_start(void) { return -1; }
static inline int  dvr_stop(void) { return 0; }
static inline int  dvr_set_preview_visible(int on) { (void)on; return -1; }
static inline int  dvr_get_frame(uint8_t* dst, uint32_t cap, uint32_t* out_len) {
    (void)dst; (void)cap; if (out_len) *out_len = 0; return -1;
}
static inline int  dvr_get_preview_rgba(uint8_t* dst, uint32_t stride, uint32_t w, uint32_t h) {
    (void)dst; (void)stride; (void)w; (void)h; return -1;
}
static inline uint32_t dvr_get_frame_seq(void) { return 0; }
static inline int  dvr_snapshot(const char* path) { (void)path; return -1; }
static inline int  dvr_record_start(const char* path) { (void)path; return -1; }
static inline int  dvr_record_stop(void) { return -1; }
static inline int  dvr_view_switch(int mode) { (void)mode; return -1; }
static inline int  dvr_get_view_mode(void) { return 0; }
static inline int  dvr_req_id(void) { return -1; }
static inline int  dvr_get_id(char* out, uint32_t size) { (void)out; (void)size; return -1; }
static inline int  dvr_req_status(void) { return -1; }
static inline void dvr_get_status(dvr_status_t* out) { if (out) { out->online = false; out->running = false; } }
static inline int  dvr_get_list(int mode) { (void)mode; return -1; }
static inline int  dvr_is_filelist_ready(void) { return 0; }
static inline void dvr_clear_skip_jpeg(void) {}
static inline int  dvr_get_file_count(int mode) { (void)mode; return 0; }
static inline int  dvr_get_file(int mode, uint16_t index, dvr_file_t* out) {
    (void)mode; (void)index; (void)out; return -1;
}
static inline int  dvr_pb_start(int mode, uint16_t index) { (void)mode; (void)index; return -1; }
static inline int  dvr_pb_pause(void) { return -1; }
static inline int  dvr_pb_stop(void) { return -1; }
static inline int  dvr_pb_ff(void) { return -1; }
static inline int  dvr_pb_fb(void) { return -1; }
static inline int  dvr_set_loop_time(uint8_t min) { (void)min; return -1; }
static inline int  dvr_format(void) { return -1; }
static inline int  dvr_restore_default(void) { return -1; }
static inline int  dvr_set_mic(uint8_t onoff) { (void)onoff; return -1; }
static inline int  dvr_set_stamp(uint8_t onoff) { (void)onoff; return -1; }
static inline int  dvr_del_file(int mode, uint16_t index) { (void)mode; (void)index; return -1; }
static inline int  dvr_set_time(const struct tm* t) { (void)t; return -1; }
static inline int  dvr_get_tf_capacity(uint32_t* used_mb, uint32_t* total_mb) {
    (void)used_mb; (void)total_mb; return -1;
}
static inline void dvr_stats_reset(void) {}

#endif /* MW_DVR_ENABLE */

#ifdef __cplusplus
}
#endif
#endif /* __DVR_MW_H__ */
