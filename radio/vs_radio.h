#ifndef VS_RADIO_H
#define VS_RADIO_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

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
#define VS_RADIO_BAND_TYPE(b) (((b) >> 8) & 0xff)
#define VS_RADIO_BAND_INDEX(b) ((b)&0xff)
#define VS_RADIO_BAND_IS_FM(b) (VS_RADIO_BAND_TYPE(b) == 0)
#define VS_RADIO_BAND_FM_COUNT 4
#define VS_RADIO_BAND_AM_COUNT 4
#define VS_RADIO_BAND_COUNT 8

enum {
    VS_RADIO_SCAN_AS = 1,
    VS_RADIO_SCAN_PLAY = 2,
    VS_RADIO_SCAN_UP = 3,
    VS_RADIO_SCAN_DOWN = 4,
    VS_RADIO_SCAN_PRESET = 5,
    VS_RADIO_SCAN_RDS = 6,
};
enum {
    VS_RADIO_ICON_TP = 0x01,
    VS_RADIO_ICON_TA = 0x02,
    VS_RADIO_ICON_RDS = 0x04,
};
#define VS_RADIO_PS_MAX 8
#define VS_RADIO_RT_MAX 64

typedef struct {
    int freq;
    int scan_type;
    bool stereo;
    bool local;
    bool mute;
    int level;
    int region;
    int band;
    int indexof;
    char ps[VS_RADIO_PS_MAX + 1];
    char rt[VS_RADIO_RT_MAX + 1];
    int pty;
    int rds_state;
} vs_radio_info_t;

/** 当前地区指定编码频段的范围，所有频率和步长均为 kHz。 */
typedef struct {
    int minimum;
    int maximum;
    int step;
} vs_radio_range_t;

/** 消费线程查询当前地区范围；band 为 VS_RADIO_BAND_*，out 非空。
 * 成功 0，参数错误 -EINVAL，后端范围无效 -ENODATA；失败不修改 out。 */
int vs_radio_get_range(int band, vs_radio_range_t *out);

/** 按 VS_RADIO_AREA_* 地区初始化收音，返回底层结果。 */
int vs_radio_init(int region);

/** 释放底层收音服务；调用方应先停止使用收音页面和控制入口。 */
void vs_radio_deinit(void);

/** 复制收音快照到 out；NULL 无操作，频率单位 kHz。 */
void vs_radio_get_info(vs_radio_info_t *out);

/** 读取当前编码频段，使用 VS_RADIO_BAND_TYPE/INDEX 拆分。 */
int vs_radio_get_band(void);

/** 读取指定频段的预置频率到 out，最多 max 项；数量及错误码沿用底层。 */
int vs_radio_get_preset(int band, int *out, int max);

/** 保存指定频段的 count 个预置频率，freqs 单位 kHz；返回底层结果。 */
int vs_radio_set_preset(int band, const int *freqs, int count);

/** 查询底层是否正在搜索电台。 */
bool vs_radio_is_scanning(void);

/** 设置收音器静音；与 vs_audio 的输出路由静音属于不同层。 */
int vs_radio_set_mute(bool mute);

/** 设置本地/远程搜台模式，返回底层结果。 */
int vs_radio_set_local(bool local);

/** 调用底层上一台搜索，方向语义以 radio_mw 为准，UI 不应当作步进调频。 */
int vs_radio_prev(void);

/** 调用底层下一台搜索，方向语义以 radio_mw 为准，UI 不应当作步进调频。 */
int vs_radio_next(void);

/** 按底层当前频段步长向高频调节，返回底层结果。 */
int vs_radio_step_up(void);

/** 按底层当前频段步长向低频调节，返回底层结果。 */
int vs_radio_step_down(void);

/** 启动 VS_RADIO_SCAN_* 指定的搜索类型，返回底层启动结果。 */
int vs_radio_scan(int type);

/** 启动全频段扫描并按底层规则保存预置，count 为请求保存数量。 */
int vs_radio_scan_as(int count);

/** 停止正在进行的搜索，返回底层结果。 */
int vs_radio_scan_stop(void);

/** 按 seconds 轮播预置电台；具体轮播流程由中间件执行。 */
void vs_radio_preset_play(int seconds);

/** 停止预置电台轮播。 */
void vs_radio_preset_stop(void);

/** 设置 UI 频段、预置索引和当前频率；freq_khz 单位 kHz。 */
void vs_radio_set_uiband_freq(int band, int index, int freq_khz);

/** 切换并恢复指定编码频段，返回底层结果。 */
int vs_radio_set_band_restore(int band);

#ifdef __cplusplus
}
#endif

#endif /* VS_RADIO_H */
