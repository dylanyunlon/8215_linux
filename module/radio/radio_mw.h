/**
 * @file radio_mw.h
 * @brief 收音机中间件公共接口 -- /dev/fmradio(QN8035) FM/AM + RDS
 *
 * 设备节点等配置默认值在本文件内，运行时可被环境变量覆盖。
 *   - 设备节点等旋钮的默认值就在本文件内(见下方"本模块配置"), 运行时可被环境变量覆盖;
 *   - 全部函数受 MW_RADIO_ENABLE 裁剪: =1 走真实实现(链 lib_mw.a),
 *     =0 退化为本头文件内的 static inline 空转桩(调用点无需 #if 包裹)。
 *     注意: 类型/枚举/宏(radio_info_t、radio_band_t、RADIO_ICON_* 等)不受裁剪,
 *     始终可见 —— 设备侧 vehicle_services.c 的 _Static_assert 校验据此成立。
 *
 * 中间件实现: module/radio/radio_mw.c; 设备访问经 hal_radio(HAL 层),
 * 本模块不直接 open/ioctl 设备节点。
 *
 * 线程模型: radio_init() 后中间件内部启动 reader 线程独占消费驱动上报事件,
 * 解析后更新状态并回调应用注册的事件回调(kfifo 是共享的, 应用只需一个 reader)。
 *
 * 频率单位约定: 所有频率接口统一使用 KHz, 如 100100 表示 100.1MHz,
 * 1710 表示 AM 1.710MHz。
 */
#ifndef __RADIO_MW_H__
#define __RADIO_MW_H__

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include "dev_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ================= 本模块配置（默认值在这里，可外部 -D 覆盖） =================
 * 板级 dev_config.h 只保留总开关 MW_RADIO_ENABLE；其余旋钮随模块走，需要改动时用编译器
 * 开关覆盖即可(例: -DMW_RADIO_AS_DEFAULT_N=20)：
 *   MW_RADIO_DEV             默认设备节点(运行时可被 MW_RADIO_DEV_ENV 环境变量覆盖)
 *   MW_RADIO_DEV_ENV         覆盖设备节点路径的环境变量名
 *   MW_RADIO_DEFAULT_REGION  mw_init 自动初始化用的地区(RADIO_AREA_*, 4=CHINA)
 *   MW_RADIO_AS_DEFAULT_N    AS 自动搜台默认最多保存台数
 *   MW_RADIO_STOP_TIMEOUT_MS deinit 等 reader/preset 线程退出的超时(ms) */
#ifndef MW_RADIO_DEV
#define MW_RADIO_DEV              "/dev/fmradio"
#endif
#ifndef MW_RADIO_DEV_ENV
#define MW_RADIO_DEV_ENV          "RADIO_DEV_PATH"
#endif
#ifndef MW_RADIO_DEFAULT_REGION
#define MW_RADIO_DEFAULT_REGION   4
#endif
#ifndef MW_RADIO_AS_DEFAULT_N
#define MW_RADIO_AS_DEFAULT_N     18
#endif
#ifndef MW_RADIO_STOP_TIMEOUT_MS
#define MW_RADIO_STOP_TIMEOUT_MS  1000
#endif

/* ================= 设备节点 ================= */
#ifndef RADIO_DEV_PATH
#define RADIO_DEV_PATH        MW_RADIO_DEV      /* 默认设备节点 */
#endif
#ifndef RADIO_DEV_PATH_ENV
#define RADIO_DEV_PATH_ENV    MW_RADIO_DEV_ENV  /* 可用环境变量覆盖节点路径 */
#endif

/* ================= SID 命令常量（与驱动 STATUS_SID 对齐） =================
 * 写命令载荷末尾固定带 1 字节 tag（命令序号），驱动用它标记本次命令的响应。 */

/* --- 写命令（应用 → 驱动） --- */
#define RADIO_SID_AREA        0x01   /* 设地区   {region, tag} */
#define RADIO_SID_FREQ        0x03   /* 设频率   {freqL,freqM,freqH,tag}, 单位 KHz */
#define RADIO_SID_SEEK        0x04   /* 搜台     {type, tag} */
#define RADIO_SID_LOCAL       0x0a   /* 本地/远地 {enable, tag} */
#define RADIO_SID_RDS_SETPTY  0x10   /* RDS PTY  {type, tag} */
#define RADIO_SID_RDS_AF      0x11   /* RDS AF   {enable, tag} */
#define RADIO_SID_RDS_TA      0x12   /* RDS TA   {enable, tag} */
#define RADIO_SID_RDS_REG     0x13   /* RDS REG  {enable, tag} */
#define RADIO_SID_RDS_EON     0x14   /* RDS EON  {enable, tag} */
#define RADIO_SID_POWER       0xf1   /* 休眠/唤醒 {on, tag}  (1=唤醒, 0=休眠) */

/* --- 读命令（应用 → 驱动，阻塞读取上报） --- */
#define RADIO_SID_CURRENT     0x05   /* 读当前状态(阻塞)/ 驱动上报频率状态 */
#define RADIO_SID_VERSION     0xf0   /* 读芯片版本, 返回 "qn8035" */

/* --- 驱动上报的 RDS 报文 SID（驱动 → 应用） --- */
#define RADIO_SID_RDS_INFO    0x21   /* RDS 图标(TP/TA/RDS) */
#define RADIO_SID_RDS_PTY     0x22   /* PTY 类型 */
#define RADIO_SID_RDS_PS      0x26   /* PS 台名(8字节) */
#define RADIO_SID_RDS_PI      0x27   /* PI 码(驱动当前不上报, 预留) */
#define RADIO_SID_RDS_CT      0x28   /* CT 时钟(驱动当前不上报, 预留) */
#define RADIO_SID_RDS_RT      0x29   /* RT 电台文本(64字节) */

/* CURRENT(0x05) 报文 flags 字节的位定义（与驱动 SETTING 掩码对齐） */
#define RADIO_FLAG_MUTE       0x02   /* 1=静音(调谐/搜台过程自动静音) */
#define RADIO_FLAG_ST_SET     0x04   /* 设置值: 1=立体声模式 ST */
#define RADIO_FLAG_DX_LOC     0x20   /* 设置值: 1=LOCAL(本地), 0=DX(远地) */
#define RADIO_FLAG_ST_INFO    0x40   /* 状态值: 1=当前实际是立体声, 0=单声道 */

/* RDS_INFO(0x21) 报文图标字节的位定义 */
#define RADIO_ICON_TP         0x01   /* 1=节目是交通节目 */
#define RADIO_ICON_TA         0x02   /* 1=正在播交通公告 */
#define RADIO_ICON_RDS        0x04   /* 1=已同步到 RDS 电台 */

/* ================= 地区 ================= */
/* 与驱动 FREQ_AREA 一一对应; 决定 FM/AM 频段范围与步进(见频率信息表)。 */
typedef enum {
    RADIO_AREA_USA = 0,
    RADIO_AREA_EUROPE,
    RADIO_AREA_LATIN,
    RADIO_AREA_OIRT,
    RADIO_AREA_CHINA,
    RADIO_AREA_JAPAN,
    RADIO_AREA_AUSTRALIA,
    RADIO_AREA_LATIN2,
    RADIO_AREA_NUM,
} radio_area_t;

/* ================= 搜台类型 ================= */
/* 与驱动 SEEK_STATUS 一致。 */
typedef enum {
    RADIO_SCAN_AS     = 1,   /* AS: 自动搜索当前波段全部电台, 结束自动存入 preset */
    RADIO_SCAN_PLAY   = 2,   /* 搜索播放: 每搜到一个有效台播放 5s 后继续搜索 */
    RADIO_SCAN_UP     = 3,   /* 向上搜一个台, 搜到即停 */
    RADIO_SCAN_DOWN   = 4,   /* 向下搜一个台, 搜到即停 */
    RADIO_SCAN_PRESET = 5,   /* 预置点循环播放(PS), 中间件内部处理 */
    RADIO_SCAN_RDS    = 6,   /* RDS 专项搜索(按已开启的 TA/PTY 条件) */
} radio_scan_t;

/* ================= 波段 =================
 * 编码为: 值 = (band<<8) | index
 *   band  : 0=FM, 1=AM
 *   index : 波段序号 0~3, 对应 FM1~FM4 / AM1~AM4
 * 例: RADIO_BAND_FM2 = (0<<8)|1, RADIO_BAND_AM1 = (1<<8)|0
 */
typedef enum {
    RADIO_BAND_FM1 = 0x0000,
    RADIO_BAND_FM2 = 0x0001,
    RADIO_BAND_FM3 = 0x0002,
    RADIO_BAND_FM4 = 0x0003,
    RADIO_BAND_AM1 = 0x0100,
    RADIO_BAND_AM2 = 0x0101,
    RADIO_BAND_AM3 = 0x0102,
    RADIO_BAND_AM4 = 0x0103,
} radio_band_t;

#define RADIO_BAND_TYPE(b)   ((uint8_t)((b) >> 8))    /* 波段类型: 0=FM 1=AM */
#define RADIO_BAND_INDEX(b)  ((uint8_t)((b) & 0xff))  /* 波段序号: 0~3 */
#define RADIO_BAND_IS_FM(b)  (RADIO_BAND_TYPE(b) == 0)
#define RADIO_BAND_FM_COUNT  4                        /* FM 波段个数 */
#define RADIO_BAND_AM_COUNT  4                        /* AM 波段个数 */
#define RADIO_BAND_COUNT     8                        /* 波段总数 FM+AM */

/* RDS 文本长度 */
#define RADIO_PS_MAX   8      /* PS 台名最大字符数 */
#define RADIO_RT_MAX   64     /* RT 电台文本最大字符数 */

/* ================= 事件（回调的 event 参数） ================= */
enum {
    RADIO_EVENT_STATE        = 1,    /* 频率/立体声/本地/信号 等状态变化, info 有效 */
    RADIO_EVENT_SCAN_DONE    = 2,    /* 搜台结束, text 为 "as"/"up"/"down" */
    RADIO_EVENT_RDS_STATE    = 4,    /* RDS 图标(TP/TA/RDS)变化, info 有效 */
    RADIO_EVENT_LIST_CHANGED = 7,    /* preset 列表变化, text 如 "FM-1:100100,102900" */
    RADIO_EVENT_PS_DONE      = 8,    /* 预置点循环播放结束 */
    RADIO_EVENT_RDS_INFO     = 0x21, /* RDS 图标原始报文 */
    RADIO_EVENT_RDS_PTY      = 0x22, /* PTY 变化 */
    RADIO_EVENT_RDS_PS       = 0x26, /* PS 台名变化, text 为台名字符串 */
    RADIO_EVENT_RDS_PI       = 0x27, /* PI 码(预留) */
    RADIO_EVENT_RDS_CT       = 0x28, /* CT 时钟(预留) */
    RADIO_EVENT_RDS_RT       = 0x29, /* RT 文本变化, text 为文本字符串 */
};

/* ================= 状态结构 ================= */
typedef struct {
    int  freq;        /* 当前频率 KHz, 如 100100 = 100.1MHz */
    int  scan_type;   /* 当前搜台类型(0=空闲)，取值见 radio_scan_t */
    bool stereo;      /* 当前实际立体声状态 */
    bool local;       /* 1=LOCAL(本地), 0=DX(远地) */
    bool mute;        /* 驱动静音标志(调谐/搜台过程自动静音) */
    int  level;       /* 信号强度 0~15, 越大越强 */
    int  region;      /* 当前地区, radio_area_t */
    int  band;        /* 当前波段, radio_band_t */
    int  indexof;     /* 当前频率在当前波段 preset 列表中的下标(从0开始);
                          -1 表示当前频率不在 preset 中 */
    char ps[RADIO_PS_MAX + 1];   /* PS 台名(最大8字符), 以 '\0' 结尾 */
    char rt[RADIO_RT_MAX + 1];   /* RT 电台文本, 以 '\0' 结尾 */
    int  pty;         /* 当前电台 PTY 类型(0~31) */
    int  rds_state;   /* RDS 图标, RADIO_ICON_TP|TA|RDS 的位组合 */
} radio_info_t;

/* 事件回调函数指针
 * @event     : RADIO_EVENT_* 之一
 * @info      : 当前状态快照; 仅 RADIO_EVENT_STATE/RDS_STATE 时有意义
 * @text      : 字符串型事件内容(PS/RT/SCAN_DONE/LIST_CHANGED), 其余为 NULL
 * @userdata  : 注册回调时传入的用户数据, 原样回传
 */
typedef void (*radio_event_cb_t)(int event, const radio_info_t *info,
                                 const char *text, void *userdata);

/* ================= 对外函数(可按 MW_RADIO_ENABLE 裁剪) ================= */

#if MW_RADIO_ENABLE

/* ================= 生命周期 ================= */

/* radio_init - 初始化收音机中间件
 * @region: 地区, RADIO_AREA_* 之一(0~RADIO_AREA_NUM-1), 非法值回退为中国
 *
 * 打开设备节点(默认 /dev/fmradio, 可用环境变量 RADIO_DEV_PATH 或
 * radio_set_dev_path() 覆盖), 向驱动下发设地区命令, 启动 reader 线程。
 * 多次调用不会重复初始化。
 *
 * @return: 0 成功; -1 打开设备失败
 */
int  radio_init(int region);

/* radio_deinit - 反初始化
 *
 * 停止 preset 循环播放线程和 reader 线程, 关闭设备节点。
 * 应用退出前应调用, 释放线程资源。
 */
void radio_deinit(void);

/* radio_set_dev_path - 自定义设备节点路径
 * @path: 节点路径; 传 NULL 恢复默认 /dev/fmradio
 *
 * 必须在 radio_init() 之前调用, 之后调用无效。
 */
void radio_set_dev_path(const char *path);

/* ================= 基础命令 =================
 * 以下命令均返回本次命令的 tag(0~255, 用于在事件流中辨认响应), 失败返回负 errno。 */

/* radio_set_region - 切换地区
 * @region: 地区, RADIO_AREA_* 之一
 *
 * 切换地区会清除所有 preset(频段范围已变)。
 * @return: tag 或负 errno
 */
int  radio_set_region(int region);

/* radio_set_freq - 设频率
 * @freq_khz: 目标频率, 单位 KHz(如 100100 = 100.1MHz)
 *
 * 立即同步本地 freq 状态; 实际调谐结果以驱动上报为准。
 * @return: tag 或负 errno
 */
int  radio_set_freq(int freq_khz);

/* radio_scan - 发起搜台
 * @type: RADIO_SCAN_AS/PLAY/UP/DOWN/RDS
 *
 * RADIO_SCAN_PRESET 直接转 radio_preset_play(5)。
 * 搜台结束通过 RADIO_EVENT_SCAN_DONE 回调通知。
 * @return: tag 或负 errno
 */
int  radio_scan(int type);

/* radio_scan_as - AS 自动搜索
 * @count: 最多保存的电台数(结束排序后取信号最强的 count 个)
 *
 * 等价 radio_scan(RADIO_SCAN_AS) 并设置保存台数。
 * @return: tag 或负 errno
 */
int  radio_scan_as(int count);

/* radio_set_stereo - 立体声/单声道
 * @enable: true=立体声, false=单声道
 *
 * 注意: 驱动 do_cmd_write 未实现立体声 SID，立体声随硬件自动。
 * 立体声随硬件自动。此处仅记录意向, 实际状态由驱动上报。
 * @return: 恒为 0
 */
int  radio_set_stereo(bool enable);

/* radio_set_local - 本地/远地灵敏度切换
 * @enable: true=LOCAL(本地, 只收强台), false=DX(远地, 收弱台)
 * @return: tag 或负 errno
 */
int  radio_set_local(bool enable);

/* radio_set_mute - 静音
 * @mute: true=静音, false=恢复
 *
 * 驱动无静音 SID(调谐/搜台时驱动自动静音), 此接口仅更新本地状态并触发
 * RADIO_EVENT_STATE, 供应用自行联动音频通路。
 * @return: 恒为 0
 */
int  radio_set_mute(bool mute);

/* radio_set_power - 休眠/唤醒芯片
 * @on: true=唤醒, false=休眠
 * @return: tag 或负 errno
 */
int  radio_set_power(bool on);

/* radio_set_pty - RDS PTY 类型搜索
 * @type: 目标 PTY 类型(0~31)，遵循 RDS PTY 定义
 * @return: tag 或负 errno
 */
int  radio_set_pty(int type);

/* radio_set_af - 打开/关闭 RDS AF(替代频率自动切换)
 * @enable: true=开, false=关
 * @return: tag 或负 errno
 */
int  radio_set_af(bool enable);

/* radio_set_ta - 打开/关闭 RDS TA(交通公告)
 * @enable: true=开, false=关
 * @return: tag 或负 errno
 */
int  radio_set_ta(bool enable);

/* radio_set_reg - 打开/关闭 RDS REG(地区/国家模式, 影响 PI 匹配)
 * @enable: true=开, false=关
 * @return: tag 或负 errno
 */
int  radio_set_reg(bool enable);

/* radio_set_eon - 打开/关闭 RDS EON(增强其他网络)
 * @enable: true=开, false=关
 * @return: tag 或负 errno
 */
int  radio_set_eon(bool enable);

/* radio_get_version - 读芯片版本
 * @buf: 输出缓冲区(至少 8 字节)
 * @len: 缓冲区长度
 *
 * 成功时 buf 为字符串 "qn8035"。
 * @return: 读取字节数(>=0), 失败返回负 errno
 */
int  radio_get_version(char *buf, size_t len);

/* ================= 高层操作 ================= */

/* radio_set_band - 设定当前波段
 * @band: 波段, radio_band_t
 *
 * 仅记录本地波段选择, 配合 preset/step 使用。
 * @return: 0 成功; -EINVAL 非法波段值(只有 radio_band_t 编码 FM1~FM4/AM1~AM4 合法)
 */
int  radio_set_band(radio_band_t band);

/* radio_step_up - 向上步进一个频点
 *
 * 按当前频率所在频段(由 IS_FM_FREQ 判定)的 step 步进, 越界回绕到另一端。
 * @return: 步进后的频率(KHz)
 */
int  radio_step_up(void);

/* radio_step_down - 向下步进一个频点
 * @return: 步进后的频率(KHz)
 */
int  radio_step_down(void);

/* radio_next - 跳到当前波段 preset 的下一个频点
 * @return: 切换后的频率(KHz); 无 preset 时返回 0
 */
int  radio_next(void);

/* radio_prev - 跳到当前波段 preset 的上一个频点
 * @return: 切换后的频率(KHz); 无 preset 时返回 0
 */
int  radio_prev(void);

/* radio_set_uiband_freq - 设置波段+preset下标+频率(切到指定电台)
 * @band  : 波段, radio_band_t
 * @index : 该频点在 preset 列表中的下标(从0开始); -1 表示不在 preset 中
 * @freq_khz: 目标频率 KHz
 *
 * 频率超出该波段范围时忽略。设置后更新当前波段与 indexof 并触发事件。
 */
void radio_set_uiband_freq(radio_band_t band, int index, int freq_khz);

/* radio_preset_play - 循环播放当前波段 preset
 * @seconds: 每个频点播放时长(秒), 范围 1~60
 *
 * 依次把 preset 频点切过去, 每频点停留 seconds 秒, 播完一轮触发
 * RADIO_EVENT_PS_DONE 后自动结束。可用 radio_preset_stop() 提前停止。
 */
void radio_preset_play(int seconds);

/* radio_preset_stop - 停止 preset 循环播放 */
void radio_preset_stop(void);

/* ================= preset 管理 ================= */

/* radio_get_preset - 读取某波段的 preset 列表
 * @band: 波段
 * @out : 输出数组
 * @max : out 容量
 * @return: 实际拷贝的频点数; 参数非法返回负 errno
 */
int  radio_get_preset(radio_band_t band, int *out, int max);

/* radio_set_preset - 写入某波段的 preset 列表
 * @band : 波段
 * @freqs: 频点数组(KHz)
 * @n    : 频点个数
 * @return: 0 成功; 参数非法返回负 errno
 */
int  radio_set_preset(radio_band_t band, const int *freqs, int n);

/* radio_clear_preset - 清空某波段 preset
 * @band: 波段
 */
void radio_clear_preset(radio_band_t band);

/* radio_preset_save - 保存全部 preset 到文件
 * @path: 文件路径
 *
 * 格式: 每行 "band, freq1,freq2,..." (band 为 0~7)。
 * @return: 0 成功; -1 打开文件失败
 */
int  radio_preset_save(const char *path);

/* radio_preset_load - 从文件加载全部 preset
 * @path: 文件路径
 * @return: 0 成功; -1 打开文件失败
 */
int  radio_preset_load(const char *path);

/* ================= 查询 ================= */

/* radio_get_freq - 查询当前频率
 * @return: 频率(KHz)
 */
int  radio_get_freq(void);

/* radio_get_region - 查询当前地区
 * @return: radio_area_t
 */
int  radio_get_region(void);

/* radio_get_band - 查询当前波段
 * @return: radio_band_t
 */
int  radio_get_band(void);

/* radio_get_info - 拷贝当前状态快照
 * @out: 输出结构
 */
void radio_get_info(radio_info_t *out);

/* radio_get_fm_range - 查询当前地区 FM 频段范围
 * @min/max/step: 输出参数, 单位 KHz
 */
void radio_get_fm_range(int *min, int *max, int *step);

/* radio_get_am_range - 查询当前地区 AM 频段范围
 * @min/max/step: 输出参数, 单位 KHz
 */
void radio_get_am_range(int *min, int *max, int *step);

/* ================= 回调注册 ================= */

/* radio_set_callback - 注册事件回调
 * @cb      : 回调函数, 传 NULL 取消注册
 * @userdata: 用户数据, 回调时原样回传
 *
 * 回调在 reader 线程上下文中执行, 内部已持锁快照, 可直接调用本库查询接口,
 * 但不要在回调里调用阻塞命令(会拖慢事件消费)。
 */
void radio_set_callback(radio_event_cb_t cb, void *userdata);

/* ================= 默认预置与状态管理 ================= */

/* 取消当前搜台：重新调谐到当前频率打断驱动扫描，并复位内部搜索状态。 */
int  radio_scan_stop(void);

/* 切换波段并恢复该波段上次记忆的频率/预置下标。 */
int  radio_set_band_restore(radio_band_t band);

/* 搜索状态互斥查询：
 * 任意时刻至多一个搜索在进行，UI 据此显示"搜索中"状态。 */
bool radio_is_as(void);        /* AS 自动搜台进行中 */
bool radio_is_scan(void);      /* 手动搜索(边搜边播)进行中 */
bool radio_is_seek(void);      /* 上下搜台(seek)进行中 */
bool radio_is_ps(void);        /* 预置循环播放进行中 */
bool radio_is_scanning(void);  /* 任意搜索进行中(AS|SCAN|SEEK|RDS) */

/* 应用当前地区的默认预置表到全部波段。
 * 首次启动 / 地区切换后调用, 保证初始化即有预置可用(预置是产品默认台, 不是搜台结果)。 */
void radio_apply_default_presets(void);

/* 状态持久化: 保存/加载 region/freq/band/index 及各波段 lastFreq/lastIndex。
 * 客户端在初始化后调用 load、退出前调用 save, 使重启后回到上次状态。 */
int  radio_state_save(const char* path);
int  radio_state_load(const char* path);

#else /* MW_RADIO_ENABLE=0: 空转内联桩, 调用点无需 #if 包裹 */

/* 桩期类型/枚举/宏仍完整保留(上方未裁剪), 故编译期校验照常通过;
 * 函数退化为静态内联空实现: 不打开设备、不建线程, 查询返回 0/false、控制返回 -1。 */
static inline int  radio_init(int region) { (void)region; return -1; }
static inline void radio_deinit(void) {}
static inline void radio_set_dev_path(const char* path) { (void)path; }
static inline int  radio_set_region(int region) { (void)region; return -1; }
static inline int  radio_set_freq(int freq_khz) { (void)freq_khz; return -1; }
static inline int  radio_scan(int type) { (void)type; return -1; }
static inline int  radio_scan_as(int count) { (void)count; return -1; }
static inline int  radio_set_stereo(bool enable) { (void)enable; return 0; }
static inline int  radio_set_local(bool enable) { (void)enable; return -1; }
static inline int  radio_set_mute(bool mute) { (void)mute; return 0; }
static inline int  radio_set_power(bool on) { (void)on; return -1; }
static inline int  radio_set_pty(int type) { (void)type; return -1; }
static inline int  radio_set_af(bool enable) { (void)enable; return -1; }
static inline int  radio_set_ta(bool enable) { (void)enable; return -1; }
static inline int  radio_set_reg(bool enable) { (void)enable; return -1; }
static inline int  radio_set_eon(bool enable) { (void)enable; return -1; }
static inline int  radio_get_version(char* buf, size_t len) { (void)buf; (void)len; return -1; }
static inline int  radio_set_band(radio_band_t band) { (void)band; return 0; }
static inline int  radio_step_up(void) { return 0; }
static inline int  radio_step_down(void) { return 0; }
static inline int  radio_next(void) { return 0; }
static inline int  radio_prev(void) { return 0; }
static inline void radio_set_uiband_freq(radio_band_t band, int index, int freq_khz) {
    (void)band; (void)index; (void)freq_khz;
}
static inline void radio_preset_play(int seconds) { (void)seconds; }
static inline void radio_preset_stop(void) {}
static inline int  radio_get_preset(radio_band_t band, int* out, int max) {
    (void)band; (void)out; (void)max; return -1;
}
static inline int  radio_set_preset(radio_band_t band, const int* freqs, int n) {
    (void)band; (void)freqs; (void)n; return -1;
}
static inline void radio_clear_preset(radio_band_t band) { (void)band; }
static inline int  radio_preset_save(const char* path) { (void)path; return -1; }
static inline int  radio_preset_load(const char* path) { (void)path; return -1; }
static inline int  radio_get_freq(void) { return 0; }
static inline int  radio_get_region(void) { return 0; }
static inline int  radio_get_band(void) { return 0; }
static inline void radio_get_info(radio_info_t* out) { (void)out; }
static inline void radio_get_fm_range(int* min, int* max, int* step) {
    (void)min; (void)max; (void)step;
}
static inline void radio_get_am_range(int* min, int* max, int* step) {
    (void)min; (void)max; (void)step;
}
static inline void radio_set_callback(radio_event_cb_t cb, void* userdata) {
    (void)cb; (void)userdata;
}
static inline int  radio_scan_stop(void) { return -1; }
static inline int  radio_set_band_restore(radio_band_t band) { (void)band; return 0; }
static inline bool radio_is_as(void) { return false; }
static inline bool radio_is_scan(void) { return false; }
static inline bool radio_is_seek(void) { return false; }
static inline bool radio_is_ps(void) { return false; }
static inline bool radio_is_scanning(void) { return false; }
static inline void radio_apply_default_presets(void) {}
static inline int  radio_state_save(const char* path) { (void)path; return -1; }
static inline int  radio_state_load(const char* path) { (void)path; return -1; }

#endif /* MW_RADIO_ENABLE */

#ifdef __cplusplus
}
#endif
#endif /* __RADIO_MW_H__ */
