/**
 * @file radio_mw.c
 * @brief 收音机中间件 -- /dev/fmradio(QN8035) 驱动封装(SID ioctl 协议 + 事件分发)
 *
 * 整文件受 MW_RADIO_ENABLE 控制(见 dev_config.h)。
 *
 * 公共接口保持稳定，vehicle_services 的 vs_radio_* 门面在调用侧做字段级快照转换。
 *
 * 协议说明(与内核驱动 radio_platfrom.c 一一对应, 见 hal_radio.h):
 *   - 写命令: ioctl(_IOC(_IOC_WRITE, SID, 0, len+1), buf)
 *   - 读事件: ioctl(_IOC(_IOC_READ,  0x05, 0, N),    buf) 阻塞读取
 *   - 频率单位统一 KHz(100100 = 100.1MHz, 1710 = AM 1.710MHz)
 */
#include "radio_mw.h"

#if MW_RADIO_ENABLE

#include "hal_radio.h"
#include "mw_modules.h"
#include "mw_pthread.h"
#include "mw_log.h"
#include "osal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

/* ================= 频率信息表(与驱动 FREQ_INFO 对齐, 单位 KHz) ================= */
static const int g_freq_info[RADIO_AREA_NUM][2][3] = {
    /* area             FM {min, max, step}          AM {min, max, step}   */
    /* USA       */ {{ 87500, 107900, 200}, { 530, 1710, 10}},
    /* EUROPE    */ {{ 87500, 108000,  50}, { 522, 1620,  9}},
    /* LATIN     */ {{ 87500, 108000, 100}, { 520, 1710, 10}},
    /* OIRT      */ {{ 65000,  74000, 100}, { 531, 1620,  9}},
    /* CHINA     */ {{ 87500, 108000, 100}, { 531, 1629,  9}},
    /* JAPAN     */ {{ 76000,  90000, 100}, { 522, 1629,  9}},
    /* AUSTRALIA */ {{ 87500, 108000, 100}, { 531, 1602,  9}},
    /* LATIN2    */ {{ 76000, 108000, 100}, { 520, 1710, 10}},
};

#define IS_FM_FREQ(f)  ((f) > 60000)   /* 与驱动 IsRadioInFM 一致: >60MHz 视为 FM */

#define PRESET_MAX_STATIONS 128
#define SCAN_MAX_STATIONS   128

/* ================= 默认预置槽位数 =================
 * 每波段默认填充 18 个槽位，频点按当前地区频段范围均匀生成。
 * 默认预置为产品定义的初始电台，真实电台由 AS 搜台后覆盖。 */
#define DEFAULT_PRESET_N 18

/* ================= 全局状态 ================= */
static char        g_dev_path[128] = RADIO_DEV_PATH;
static hal_radio_t *g_dev      = NULL;    /* 设备句柄(hal_radio), NULL=未打开 */
static volatile int g_run      = 0;
static osal_sem_t  *g_reader_done = NULL; /* reader 线程退出信号(替代 pthread_join) */
static osal_sem_t  *g_ps_done     = NULL; /* preset 播放线程退出信号 */
static volatile int g_ps_started  = 0;    /* preset 播放线程已拉起(避免无谓等待) */
static int         g_ps_seconds   = 5;    /* preset 播放每频点停留秒数(线程无入参) */

static osal_mutex_t g_lock = OSAL_MUTEX_INIT;

#define RADIO_THREAD_STOP_MS MW_RADIO_STOP_TIMEOUT_MS

static int         g_tag       = 0;       /* 命令序号, 低8位作为报文 tag */
static int         g_region    = RADIO_AREA_CHINA;
static int         g_band      = RADIO_BAND_FM1;
static int         g_scan_type = 0;       /* 发起中的搜台类型, 0=空闲 */
static bool        g_scan_started;
static int         g_scan_count = 0;      /* AS 搜台最大保存台数 */

static radio_info_t g_info;               /* 当前状态 */

/* 搜台结果暂存 */
typedef struct {
    int freq;
    int level;
} radio_scan_ent_t;
static radio_scan_ent_t g_scanned[SCAN_MAX_STATIONS];
static int g_scanned_n;

/* preset: [8 个波段][至多 PRESET_MAX_STATIONS 个频点] */
static int g_presets[RADIO_BAND_COUNT][PRESET_MAX_STATIONS];
static int g_preset_n[RADIO_BAND_COUNT];

/* 每波段记忆的"上次频率/上次预置下标"：
 * 切换波段时恢复到上次听的位置，而不是回落到频段下限。freq=0 表示未记忆。 */
static int g_last_freq[RADIO_BAND_COUNT];
static int g_last_indx[RADIO_BAND_COUNT];

static volatile int g_ps_run  = 0;        /* preset 循环播放运行标志 */

static radio_event_cb_t g_cb  = NULL;
static void *g_cb_ud          = NULL;

/* ================= 内部工具 ================= */

/* 低8位有效 tag 递增 */
static int next_tag(void)
{
    g_tag = (g_tag + 1) & 0xff;
    return g_tag;
}

/* 波段转字符串, 如 FM-1 / AM-3（band 为 radio_band_t, index 从 1 开始显示） */
static void band_to_str(int band, char *out, size_t len)
{
    snprintf(out, len, "%s-%d",
             RADIO_BAND_IS_FM(band) ? "FM" : "AM",
             RADIO_BAND_INDEX(band) + 1);
}

/* 重置状态结构为默认值; indexof=-1 表示"当前频率不在 preset 中" */
static void info_reset(radio_info_t *info)
{
    memset(info, 0, sizeof(*info));
    info->indexof = -1;
    info->region  = g_region;
    info->band    = g_band;
}

/* 查询当前地区下某频段的范围与步进
 * @fm: 1=FM, 0=AM
 * @min/max/step: 输出参数(单位 KHz) */
static void get_range(int fm, int *min, int *max, int *step)
{
    const int *r = g_freq_info[g_region][fm ? 0 : 1];
    *min  = r[0];
    *max  = r[1];
    *step = r[2];
}

/* 编码波段值 -> 内部 0~7 数组下标(FM1..FM4=0..3, AM1..AM4=4..7)。
 * 为什么必须有此转换: 波段值编码为 (type<<8)|index(AM 为 0x01xx, 如 AM1=0x0100=256),
 * 不能直接当 g_presets/g_last_freq 等数组下标用 —— FM 恰好是 0..3 能凑合, 但 AM 会越界。
 * 波段值中的 AM 编码为 0x01xx，不能直接作为 8 波段数组下标。 */
static int band_to_index(int band)
{
    return RADIO_BAND_IS_FM(band) ? RADIO_BAND_INDEX(band)
                                  : (RADIO_BAND_INDEX(band) + RADIO_BAND_FM_COUNT);
}

/* 波段编码值是否合法: FM1~FM4(0x0000~0x0003) / AM1~AM4(0x0100~0x0103)。
 * 与 band_to_index 的内部槽位下标(0~7)是两回事 —— 把槽位下标当 band 用,
 * 界面/日志就会印出 FM-5..FM-8 这种读不通的波段名。 */
static int band_is_valid(int band)
{
    if (RADIO_BAND_TYPE(band) == 0)
        return RADIO_BAND_INDEX(band) < RADIO_BAND_FM_COUNT;
    if (RADIO_BAND_TYPE(band) == 1)
        return RADIO_BAND_INDEX(band) < RADIO_BAND_AM_COUNT;
    return 0;
}

/* 状态文件里的 band 归一化: 老文件/其它端写的是 0~7 槽位下标(FM1..FM4=0..3, AM1..AM4=4..7),
 * 换算成 radio_band_t; 已经是合法编码值就原样返回; 其它返回 -1(调用方忽略该行)。
 * 为什么必须归一: 0~7 直接当 band 用, 4~7 会被 IS_FM 判成 FM, 界面显示 FM-5..FM-8。 */
static int band_from_state_value(int v)
{
    if (v >= 0 && v < RADIO_BAND_COUNT)
        return (v < RADIO_BAND_FM_COUNT) ? v
                                         : (RADIO_BAND_AM1 + (v - RADIO_BAND_FM_COUNT));
    return band_is_valid(v) ? v : -1;
}

/* 触发事件回调: 快照当前状态后, 在锁外执行回调 */
static void fire_event(int event, const char *text)
{
    radio_info_t snap;
    radio_event_cb_t cb;
    void *ud;
    osal_mutex_lock(&g_lock);
    snap = g_info;
    cb = g_cb;
    ud = g_cb_ud;
    osal_mutex_unlock(&g_lock);
    if (cb)
        cb(event, &snap, text, ud);
}

/* ================= 设备命令封装(经 hal_radio) ================= */

/* 写命令: buf[0..len-2] 载荷, buf[len-1] = tag;
 * 返回驱动 tag(>=0)或负 errno。 */
static int radio_write_cmd(int sid, const uint8_t *buf, int len)
{
    if (!g_dev)
        return -ENODEV;

    return hal_radio_write(g_dev, (uint8_t)sid, buf, len);
}

/* 读命令: 返回读到的字节数(SID+载荷), 失败返回负 errno */
static int radio_read_cmd(int sid, uint8_t *buf, size_t cap)
{
    if (!g_dev)
        return -ENODEV;

    return hal_radio_read(g_dev, (uint8_t)sid, buf, (int)cap);
}

/* 通用命令: 载荷 value + tag */
static int send_value_cmd(int sid, uint8_t value)
{
    uint8_t buf[2] = { value, 0 };
    int tag = next_tag();
    buf[1] = (uint8_t)tag;
    return radio_write_cmd(sid, buf, sizeof(buf));
}

/* 设频率: 载荷 3 字节 LE + tag, 并同步本地状态 */
static int do_set_freq(int freq_khz)
{
    uint8_t buf[4];
    int tag = next_tag();

    buf[0] = (uint8_t)(freq_khz & 0xff);
    buf[1] = (uint8_t)((freq_khz >> 8) & 0xff);
    buf[2] = (uint8_t)((freq_khz >> 16) & 0xff);
    buf[3] = (uint8_t)tag;

    osal_mutex_lock(&g_lock);
    g_info.freq      = freq_khz;
    g_info.scan_type = 0;
    g_last_freq[band_to_index(g_band)] = freq_khz;   /* 记忆当前波段上次频率, 供切换波段时恢复 */
    osal_mutex_unlock(&g_lock);

    return radio_write_cmd(RADIO_SID_FREQ, buf, sizeof(buf));
}

/* ================= preset 排序 =================
 * 按信号强度降序 → 截断到 max → 去掉 level<gate → 按频率升序 */
static int sort_scanned_locked(int *freqs_out, int max_out, int gate, int max_count)
{
    int i, j, n = 0;
    int idx[SCAN_MAX_STATIONS];
    radio_scan_ent_t *s = g_scanned;

    if (g_scanned_n > SCAN_MAX_STATIONS)
        g_scanned_n = SCAN_MAX_STATIONS;
    for (i = 0; i < g_scanned_n; i++)
        idx[i] = i;

    /* 按 level 降序 */
    for (i = 0; i < g_scanned_n; i++)
        for (j = i + 1; j < g_scanned_n; j++)
            if (s[idx[j]].level > s[idx[i]].level) {
                int t = idx[i]; idx[i] = idx[j]; idx[j] = t;
            }

    /* 截断到 max_count */
    if (g_scanned_n > max_count)
        g_scanned_n = max_count;

    /* 去掉 level < gate */
    for (i = 0; i < g_scanned_n; i++) {
        if (s[idx[i]].level >= gate)
            idx[n++] = idx[i];
    }

    /* 按频率升序 */
    for (i = 0; i < n; i++)
        for (j = i + 1; j < n; j++)
            if (s[idx[j]].freq < s[idx[i]].freq) {
                int t = idx[i]; idx[i] = idx[j]; idx[j] = t;
            }

    if (n > max_out)
        n = max_out;
    for (i = 0; i < n; i++)
        freqs_out[i] = s[idx[i]].freq;
    return n;
}

/* 写某波段 preset 列表(调用方须已持锁) */
static void set_preset_locked(int band, const int *freqs, int n)
{
    int idx = band_to_index(band);
    if (idx < 0 || idx >= RADIO_BAND_COUNT)
        return;
    if (n > PRESET_MAX_STATIONS)
        n = PRESET_MAX_STATIONS;
    memcpy(g_presets[idx], freqs, n * sizeof(int));
    g_preset_n[idx] = n;
}

/* ================= 报文解析 ================= */

/* CURRENT: [0]=SID [1]=scantype [2]=flags [3..5]=freq [6]=level [7]=tag */
static void handle_current(const uint8_t *p, int len)
{
    int scantype, flags, freq, level, finish_type = 0;
    bool st, dxloc, changed;
    char listtext[1024] = "";
    int first_freq = 0;
    int first_band = 0;

    if (len < 8)
        return;

    scantype = p[1] & 0x0f;
    scantype = scantype == 3 ? RADIO_SCAN_DOWN : scantype == 4 ? RADIO_SCAN_UP : scantype;
    flags    = p[2];
    freq     = p[3] | (p[4] << 8) | (p[5] << 16);
    level    = p[6];
    st       = (flags & RADIO_FLAG_ST_INFO) != 0;
    dxloc    = (flags & RADIO_FLAG_DX_LOC) != 0;

    osal_mutex_lock(&g_lock);

    /* 不做 tag 过滤: 驱动仅在 FREQ/SEEK/AREA 命令时刷新 currtag,
     * LOCAL/RDS 命令后按 tag 过滤会冻结状态。用户静音由 radio_set_mute 维护。 */
    changed = (g_info.freq != freq) || (g_info.level != level) ||
              (g_info.stereo != st)  || (g_info.local != dxloc) ||
              (g_info.scan_type != scantype);

    g_info.freq      = freq;
    g_info.level     = level;
    g_info.stereo    = st;
    g_info.local     = dxloc;
    g_info.scan_type = scantype == 0 && g_scan_type != 0 && !g_scan_started ? g_scan_type : scantype;

    /* AS 搜台中收集电台 */
    if (scantype != 0 && level > 0 && g_scan_type == RADIO_SCAN_AS) {
        if (g_scanned_n < SCAN_MAX_STATIONS) {
            g_scanned[g_scanned_n].freq  = freq;
            g_scanned[g_scanned_n].level = level;
            g_scanned_n++;
        }
    }

    /* 搜台结束判定: 驱动回到 idle(scantype==0) */
    if (scantype != 0 && g_scan_type != 0) g_scan_started = true;
    if (scantype == 0 && g_scan_type != 0 && g_scan_started) {
        finish_type = g_scan_type;

        if (finish_type == RADIO_SCAN_AS) {
            int freqs[SCAN_MAX_STATIONS];
            int n = sort_scanned_locked(freqs, SCAN_MAX_STATIONS, 1, g_scan_count);
            /* 只在搜到台时才覆盖预置: 若搜到 0 个(信号差/本地模式), 保留现有默认预置,
             * 否则开机自动 AS 失败会把默认预置冲空, 导致列表空、上下台无效 */
            if (n > 0) {
                set_preset_locked(g_band, freqs, n);
                first_freq = freqs[0];
                first_band = g_band;

                /* 构造 "FM-1:87500,87900,..." 预置列表字符串 */
                {
                    char bstr[8];
                    char *dst = listtext;
                    size_t left = sizeof(listtext);
                    band_to_str(g_band, bstr, sizeof(bstr));
                    dst += snprintf(dst, left, "%s:", bstr);
                    left = sizeof(listtext) - (size_t)(dst - listtext);
                    for (int i = 0; i < n && left > 8; i++) {
                        int l = snprintf(dst, left, "%d%s", freqs[i],
                                         (i < n - 1) ? "," : "");
                        if (l < 0 || (size_t)l >= left)
                            break;
                        dst += l; left -= (size_t)l;
                    }
                }
            }
        }
        g_scan_type = 0;
        g_scanned_n = 0;
    }

    osal_mutex_unlock(&g_lock);

    if (changed)
        fire_event(RADIO_EVENT_STATE, NULL);

    if (finish_type == RADIO_SCAN_AS) {
        if (first_freq > 0) radio_set_uiband_freq((radio_band_t)first_band, 0, first_freq);
        fire_event(RADIO_EVENT_LIST_CHANGED, listtext);
        fire_event(RADIO_EVENT_SCAN_DONE, "as");
    } else if (finish_type == RADIO_SCAN_UP || finish_type == RADIO_SCAN_DOWN) {
        fire_event(RADIO_EVENT_SCAN_DONE,
                   finish_type == RADIO_SCAN_UP ? "up" : "down");
    }
}

/* RDS_INFO: [0]=SID [1]=icon(TP|TA|RDS) [2..4]=0 [5]=tag */
static void handle_rds_info(const uint8_t *p, int len)
{
    if (len < 6)
        return;
    osal_mutex_lock(&g_lock);
    g_info.rds_state = p[1];
    osal_mutex_unlock(&g_lock);
    fire_event(RADIO_EVENT_RDS_STATE, NULL);
}

/* RDS_PTY: [0]=SID [1]=pty [2]=tag */
static void handle_rds_pty(const uint8_t *p, int len)
{
    if (len < 3)
        return;
    osal_mutex_lock(&g_lock);
    g_info.pty = p[1];
    osal_mutex_unlock(&g_lock);
    fire_event(RADIO_EVENT_RDS_PTY, NULL);
}

/* RDS_PS: [0]=SID [1..8]=PS(8字节) [9]=tag */
static void handle_rds_ps(const uint8_t *p, int len)
{
    char text[RADIO_PS_MAX + 1];
    if (len < 10)
        return;
    memcpy(text, p + 1, RADIO_PS_MAX);
    text[RADIO_PS_MAX] = '\0';
    osal_mutex_lock(&g_lock);
    memcpy(g_info.ps, text, RADIO_PS_MAX + 1);
    osal_mutex_unlock(&g_lock);
    fire_event(RADIO_EVENT_RDS_PS, text);
}

/* RDS_RT: [0]=SID [1..64]=RT [65]=tag */
static void handle_rds_rt(const uint8_t *p, int len)
{
    char text[RADIO_RT_MAX + 1];
    if (len < 66)
        return;
    memcpy(text, p + 1, RADIO_RT_MAX);
    text[RADIO_RT_MAX] = '\0';
    osal_mutex_lock(&g_lock);
    memcpy(g_info.rt, text, RADIO_RT_MAX + 1);
    osal_mutex_unlock(&g_lock);
    fire_event(RADIO_EVENT_RDS_RT, text);
}

/* 按报文首字节 SID 分发到对应解析函数 */
static void handle_packet(const uint8_t *p, int len)
{
    switch (p[0]) {
    case RADIO_SID_CURRENT:  handle_current(p, len);  break;
    case RADIO_SID_RDS_INFO: handle_rds_info(p, len); break;
    case RADIO_SID_RDS_PTY:  handle_rds_pty(p, len);  break;
    case RADIO_SID_RDS_PS:   handle_rds_ps(p, len);   break;
    case RADIO_SID_RDS_RT:   handle_rds_rt(p, len);   break;
    case RADIO_SID_RDS_PI:
    case RADIO_SID_RDS_CT:
    default:
        break;   /* 当前驱动不上报 PI/CT, 预留 */
    }
}

/* ================= reader 线程 ================= */

/* reader 线程主循环: 阻塞读取驱动上报报文, 解析并触发事件回调。
 * 停止流程: 置 g_run=0 -> hal_radio_abort() 发 SIGUSR1 打断阻塞 ioctl
 *           -> 读返回 -EINTR -> 退出循环并 post done 信号量。 */
static void *reader_thread(void *arg)
{
    uint8_t pkt[160];
    (void)arg;

    mw_log_info("[radio] reader thread started\n");
    while (g_run) {
        int ret = radio_read_cmd(RADIO_SID_CURRENT, pkt, sizeof(pkt));
        if (ret < 0) {
            if (!g_run)
                break;                      /* 停止中 */
            if (ret == -EINTR)              /* hal_radio_abort() 打断 */
                continue;
            if (ret == -EINVAL || ret == -EIO || ret == -ENXIO) {
                /* 驱动/总线异常, 避免忙旋 */
                osal_delay_ms(100);
                continue;
            }
            osal_delay_ms(10);
            continue;
        }
        if (ret < 2)
            continue;
        handle_packet(pkt, ret);
    }
    if (g_reader_done)
        osal_sem_post(g_reader_done);
    mw_log_info("[radio] reader thread exit\n");
    return NULL;
}

/* 停止 reader 线程: 置退出标志 -> HAL 打断阻塞读 -> 等线程退出信号(有超时) */
static void stop_reader(void)
{
    g_run = 0;
    if (g_dev)
        hal_radio_abort(g_dev);   /* 打断阻塞中的 read ioctl */
    if (g_reader_done) {
        int r = osal_sem_timedwait(g_reader_done, RADIO_THREAD_STOP_MS);
        if (r != OSAL_OK)
            mw_log_warn("[radio] reader thread stop timeout\n");
    }
}

/* ================= preset 循环播放线程 ================= */

/* 预置点循环播放线程: 依次把当前波段 preset 频点切过去, 每个停留 g_ps_seconds 秒,
 * 播完一轮触发 RADIO_EVENT_PS_DONE 后退出; g_ps_run=0 可提前退出。
 * 注: 频点表下标须用 band_to_index(band) 换算 —— g_presets 是 8 波段数组，
 *     radio_band_t 的 AM 编码为 0x01xx，直接当下标会越界。 */
static void *preset_play_thread(void *arg)
{
    int seconds = g_ps_seconds;
    int index = 0, n;

    (void)arg;
    if (seconds <= 0)
        seconds = 5;
    if (seconds > 60)
        seconds = 60;

    mw_log_info("[radio] preset play thread started, %ds/station\n", seconds);
    while (g_ps_run) {
        int band, freq;

        osal_mutex_lock(&g_lock);
        band = band_to_index(g_band);
        n = g_preset_n[band];
        osal_mutex_unlock(&g_lock);

        if (n == 0) {
            fire_event(RADIO_EVENT_PS_DONE, "");
            g_ps_run = 0;
            break;
        }

        if (index >= n)
            index = 0;
        freq = g_presets[band][index];
        do_set_freq(freq);       /* 播放当前 preset 频点 */
        index++;

        if (index >= n) {
            /* 一轮播完, 结束 */
            fire_event(RADIO_EVENT_PS_DONE, "");
            g_ps_run = 0;
            break;
        }

        for (int i = 0; i < seconds && g_ps_run; i++)
            osal_delay_ms(1000);
    }
    /* 自然播完一轮退出: 清除"预置播放中"搜索状态 */
    osal_mutex_lock(&g_lock);
    g_info.scan_type = 0;
    osal_mutex_unlock(&g_lock);
    g_ps_run = 0;
    if (g_ps_done)
        osal_sem_post(g_ps_done);
    mw_log_info("[radio] preset play thread exit\n");
    return NULL;
}

/* 停止 preset 循环播放线程: 置退出标志并等线程退出(有超时) */
static void stop_preset_play(void)
{
    g_ps_run = 0;
    if (g_ps_done && g_ps_started) {
        int r = osal_sem_timedwait(g_ps_done, RADIO_THREAD_STOP_MS);
        if (r != OSAL_OK)
            mw_log_warn("[radio] preset play thread stop timeout\n");
        g_ps_started = 0;
    }
    /* 清除"预置播放中"的搜索状态, 使 radio_is_ps()/radio_is_scanning() 复位 */
    osal_mutex_lock(&g_lock);
    g_info.scan_type = 0;
    osal_mutex_unlock(&g_lock);
}

/* ================= 生命周期 ================= */

/* 自定义设备节点路径; path=NULL 恢复默认 /dev/fmradio */
void radio_set_dev_path(const char *path)
{
    if (path)
        snprintf(g_dev_path, sizeof(g_dev_path), "%s", path);
    else
        snprintf(g_dev_path, sizeof(g_dev_path), "%s", RADIO_DEV_PATH);
}

/** self_check: 设备句柄有效且 reader 线程在跑 -> 0, 否则 -1(注册到模块注册表) */
static int radio_selfcheck(void)
{
    if (!g_dev || !g_run)
        return -1;
    return 0;
}

/** 模块注册表存在 radio 行时注册自检钩子；未收录时跳过。 */
static void radio_register_selfcheck(void)
{
    int i;
    for (i = 0; i < (int)MW_MOD_ID_MAX; i++) {
        const mw_module_info_t *m = mw_module_get_info((mw_module_id_e)i);
        if (m && m->name && strcmp(m->name, "radio") == 0) {
            mw_module_register_check((mw_module_id_e)i, radio_selfcheck);
            return;
        }
    }
}

/* 初始化: 打开设备(支持环境变量覆盖路径)、设地区、启动 reader 线程。
 * 返回 0 成功, -1 打开设备失败。幂等: 重复调用不重复开设备。 */
int radio_init(int region)
{
    const char *env;

    if (g_dev) {
        if (region >= 0 && region < RADIO_AREA_NUM && region != g_region)
            radio_set_region(region);
        return 0;   /* 已初始化 */
    }

    env = getenv(RADIO_DEV_PATH_ENV);
    if (env && *env)
        snprintf(g_dev_path, sizeof(g_dev_path), "%s", env);

    g_dev = hal_radio_open(g_dev_path);
    if (!g_dev) {
        mw_log_error("[radio] open %s failed: %s\n", g_dev_path, strerror(errno));
        return -1;
    }

    if (region < 0 || region >= RADIO_AREA_NUM)
        region = RADIO_AREA_CHINA;
    g_region = region;

    osal_mutex_lock(&g_lock);
    info_reset(&g_info);
    g_info.region = region;
    g_tag = 0;
    g_scan_type  = 0;
    g_scan_count = MW_RADIO_AS_DEFAULT_N;  /* AS 默认最多保存台数, 可用 radio_scan_as() 覆盖 */
    g_scanned_n  = 0;
    /* 每波段记忆清空: freq=0 未记忆, index=-1 不在预置 */
    memset(g_last_freq, 0, sizeof(g_last_freq));
    for (int i = 0; i < RADIO_BAND_COUNT; i++)
        g_last_indx[i] = -1;
    osal_mutex_unlock(&g_lock);

    /* 首次初始化即填充默认预置表，保证预置列表开箱即有台
     * (预置是产品默认台，不是搜台结果)。 */
    radio_apply_default_presets();

    /* 先设地区，再启动 reader；信号处理由 hal_radio 内部负责。 */
    {
        uint8_t buf[2];
        int tag = next_tag();
        buf[0] = (uint8_t)region;
        buf[1] = (uint8_t)tag;
        radio_write_cmd(RADIO_SID_AREA, buf, sizeof(buf));
    }

    g_reader_done = osal_sem_create(0, 1);
    if (!g_reader_done) {
        mw_log_error("[radio] sem create fail\n");
        hal_radio_close(g_dev);
        g_dev = NULL;
        return -1;
    }
    g_run = 1;
    if (mw_pthread_create("radio_rd", NULL, reader_thread) != 0) {
        g_run = 0;
        osal_sem_delete(g_reader_done);
        g_reader_done = NULL;
        hal_radio_close(g_dev);
        g_dev = NULL;
        mw_log_error("[radio] reader thread create fail\n");
        return -1;
    }

    radio_register_selfcheck();
    mw_log_info("[radio] init OK: dev=%s region=%d\n", g_dev_path, region);
    return 0;
}

/* 反初始化: 停止 preset 循环播放和 reader 线程, 释放信号量, 关闭设备节点 */
void radio_deinit(void)
{
    stop_preset_play();
    stop_reader();
    if (g_reader_done) {
        osal_sem_delete(g_reader_done);
        g_reader_done = NULL;
    }
    if (g_ps_done) {
        osal_sem_delete(g_ps_done);
        g_ps_done = NULL;
    }
    if (g_dev) {
        hal_radio_close(g_dev);
        g_dev = NULL;
    }
}

/* ================= 基础命令 ================= */

/* 切换地区; 地区变化会清空旧 preset 及各波段记忆, 并重推该地区默认预置(频段范围已变) */
int radio_set_region(int region)
{
    uint8_t buf[2];
    int tag;

    if (region < 0 || region >= RADIO_AREA_NUM)
        return -EINVAL;

    osal_mutex_lock(&g_lock);
    g_region = region;
    /* 地区变化后清除旧 preset 及各波段记忆(频段范围已变, 旧值不再适用) */
    memset(g_presets, 0, sizeof(g_presets));
    memset(g_preset_n, 0, sizeof(g_preset_n));
    memset(g_last_freq, 0, sizeof(g_last_freq));
    for (int i = 0; i < RADIO_BAND_COUNT; i++)
        g_last_indx[i] = -1;
    g_info.region = region;
    tag = next_tag();
    osal_mutex_unlock(&g_lock);

    /* 地区切换后重推该地区的默认预置表，保证预置列表不空。 */
    radio_apply_default_presets();

    buf[0] = (uint8_t)region;
    buf[1] = (uint8_t)tag;
    return radio_write_cmd(RADIO_SID_AREA, buf, sizeof(buf));
}

/* 设频率(KHz); 详见头文件 */
int radio_set_freq(int freq_khz)
{
    return do_set_freq(freq_khz);
}

/* 发起搜台; RADIO_SCAN_PRESET 转 preset 循环播放, 其余下发给驱动 */
int radio_scan(int type)
{
    uint8_t buf[2];
    int tag;

    switch (type) {
    case RADIO_SCAN_AS:
    case RADIO_SCAN_PLAY:
    case RADIO_SCAN_UP:
    case RADIO_SCAN_DOWN:
    case RADIO_SCAN_RDS:
        break;
    case RADIO_SCAN_PRESET:
        radio_preset_play(5);
        return 0;
    default:
        return -EINVAL;
    }

    /* 搜索前取消 preset 循环播放 */
    stop_preset_play();

    osal_mutex_lock(&g_lock);
    g_scan_type  = type;
    g_scan_started = false;
    g_scanned_n  = 0;
    g_info.scan_type = type;
    tag = next_tag();
    osal_mutex_unlock(&g_lock);

    buf[0] = (uint8_t)(type == RADIO_SCAN_UP ? 4 : type == RADIO_SCAN_DOWN ? 3 : type);
    buf[1] = (uint8_t)tag;
    return radio_write_cmd(RADIO_SID_SEEK, buf, sizeof(buf));
}

/* AS 自动搜索: 先设定最多保存 count 个台, 再下发 AS 搜台 */
int radio_scan_as(int count)
{
    osal_mutex_lock(&g_lock);
    g_scan_count = count;
    osal_mutex_unlock(&g_lock);
    return radio_scan(RADIO_SCAN_AS);
}

/* 取消当前搜台：驱动没有独立的停止扫描命令，重新调谐到当前频率即可打断扫描，
 * 同时复位内部搜索状态，避免 UI 一直显示"搜索中"。 */
int radio_scan_stop(void)
{
    int freq;

    stop_preset_play();

    osal_mutex_lock(&g_lock);
    freq = g_info.freq;
    g_scan_type = 0;
    g_scanned_n = 0;
    g_info.scan_type = 0;
    osal_mutex_unlock(&g_lock);

    if (freq > 0)
        return do_set_freq(freq);   /* 重新调谐打断扫描 */
    return 0;
}

/* 驱动未实现立体声 SID，立体声随硬件自动。这里仅记录本地意向，
 * 状态变化由驱动 CURRENT 报文上报。 */
int radio_set_stereo(bool enable)
{
    (void)enable;
    return 0;
}

/* 本地/远地灵敏度切换 */
int radio_set_local(bool enable)
{
    return send_value_cmd(RADIO_SID_LOCAL, enable ? 1 : 0);
}

/* 静音: 驱动无静音 SID, 仅更新本地状态并触发事件 */
int radio_set_mute(bool mute)
{
    osal_mutex_lock(&g_lock);
    g_info.mute = mute;
    osal_mutex_unlock(&g_lock);
    fire_event(RADIO_EVENT_STATE, NULL);
    return 0;
}

/* 休眠/唤醒芯片 */
int radio_set_power(bool on)
{
    return send_value_cmd(RADIO_SID_POWER, on ? 1 : 0);
}

/* RDS PTY 类型搜索 */
int radio_set_pty(int type)
{
    return send_value_cmd(RADIO_SID_RDS_SETPTY, (uint8_t)type);
}

/* RDS AF(替代频率)开关 */
int radio_set_af(bool enable)
{
    return send_value_cmd(RADIO_SID_RDS_AF, enable ? 1 : 0);
}

/* RDS TA(交通公告)开关 */
int radio_set_ta(bool enable)
{
    return send_value_cmd(RADIO_SID_RDS_TA, enable ? 1 : 0);
}

/* RDS REG(地区模式)开关 */
int radio_set_reg(bool enable)
{
    return send_value_cmd(RADIO_SID_RDS_REG, enable ? 1 : 0);
}

/* RDS EON(增强其他网络)开关 */
int radio_set_eon(bool enable)
{
    return send_value_cmd(RADIO_SID_RDS_EON, enable ? 1 : 0);
}

/* 读芯片版本, 成功时 buf 为 "qn8035" */
int radio_get_version(char *buf, size_t len)
{
    int ret;

    if (len < 8)
        return -EINVAL;
    ret = radio_read_cmd(RADIO_SID_VERSION, (uint8_t *)buf, len);
    if (ret > 0)
        buf[ret < (int)len ? ret : (int)len - 1] = '\0';
    return ret;
}

/* ================= 高层操作 ================= */

/* 设定当前波段, 仅记录本地选择, 供 preset/step 使用 */
int radio_set_band(radio_band_t band)
{
    if (!band_is_valid(band))
        return -EINVAL;      /* 拒绝槽位下标(0~7)等非 radio_band_t 编码, 见 band_is_valid */

    osal_mutex_lock(&g_lock);
    g_band = band;
    g_info.band = band;
    osal_mutex_unlock(&g_lock);
    return 0;
}

/* 频段默认起始频率: 取频段下限+步进, 便于直接搜台。
 * 用于波段没有记忆时(首次进入)的兜底。 */
static int band_default_freq_locked(int band)
{
    int min, max, step;
    get_range(RADIO_BAND_IS_FM(band), &min, &max, &step);
    return min + step;
}

/* 切换波段并恢复到该波段上次记忆的频率/预置下标。
 * 各波段独立记忆上次听的位置，避免每次都从频段下限重新调。
 * 无记忆时用频段默认起始频率兜底。 */
int radio_set_band_restore(radio_band_t band)
{
    int freq, index;

    /* 校验编码波段值: type=0(FM)/1(AM), index=0..3。
     * 不能与 RADIO_BAND_COUNT(8) 比较 —— AM 波段值是 0x0100, 会误判越界 */
    if (RADIO_BAND_TYPE(band) > 1 || RADIO_BAND_INDEX(band) > 3)
        return -EINVAL;

    stop_preset_play();

    osal_mutex_lock(&g_lock);
    g_band = band;
    g_info.band = band;
    freq = g_last_freq[band_to_index(band)];
    index = g_last_indx[band_to_index(band)];
    osal_mutex_unlock(&g_lock);

    if (freq <= 0) {
        osal_mutex_lock(&g_lock);
        freq = band_default_freq_locked(band);
        osal_mutex_unlock(&g_lock);
    }

    radio_set_uiband_freq(band, index, freq);
    return freq;
}

/* 按 dir(+1 上 / -1 下)步进一个频点, 越界回绕到频段另一端 */
static int step_freq(int dir)
{
    int freq, min, max, step;
    bool fm;

    osal_mutex_lock(&g_lock);
    freq = g_info.freq;
    osal_mutex_unlock(&g_lock);

    fm = IS_FM_FREQ(freq);
    get_range(fm, &min, &max, &step);

    freq += dir * step;
    if (freq > max)
        freq = min;
    else if (freq < min)
        freq = max;

    /* 步进视为手动操作, 取消 preset 循环 */
    stop_preset_play();
    do_set_freq(freq);
    return freq;
}

/* 向上步进一个频点, 返回新频率 */
int radio_step_up(void)
{
    return step_freq(1);
}

/* 向下步进一个频点, 返回新频率 */
int radio_step_down(void)
{
    return step_freq(-1);
}

/* 按 direction(+1 下一个 / -1 上一个)在当前波段 preset 中切换
 * 基于 g_info.indexof 定位, 循环回绕; 无 preset 时返回 0 */
static int preset_switch(int direction)
{
    int band, n, idx, freq;

    stop_preset_play();

    osal_mutex_lock(&g_lock);
    band = band_to_index(g_band);
    n = g_preset_n[band];
    if (n <= 0) {
        osal_mutex_unlock(&g_lock);
        return 0;
    }
    idx = g_info.indexof;
    idx += direction;
    if (idx < 0)
        idx = n - 1;
    idx = idx % n;
    freq = g_presets[band][idx];
    g_info.indexof = idx;
    g_last_indx[band] = idx;   /* 记忆该波段当前预置下标 */
    osal_mutex_unlock(&g_lock);

    do_set_freq(freq);
    return freq;
}

/* 跳到当前波段 preset 的下一个频点 */
int radio_next(void)
{
    return preset_switch(1);
}

/* 跳到当前波段 preset 的上一个频点 */
int radio_prev(void)
{
    return preset_switch(-1);
}

/* 设置波段+preset下标+频率; index 为该频点在 preset 中的下标(-1 表示不在 preset),
 * 频率超出该波段范围时忽略 */
void radio_set_uiband_freq(radio_band_t band, int index, int freq_khz)
{
    int min, max, step;

    stop_preset_play();

    get_range(RADIO_BAND_IS_FM(band), &min, &max, &step);
    if (freq_khz < min || freq_khz > max)
        return;

    osal_mutex_lock(&g_lock);
    g_band = band;
    g_info.band = band;
    g_info.indexof = index;
    g_info.scan_type = 0;
    /* 记忆该波段上次频率/预置下标, 供下次切回此波段时恢复(波段值需转内部下标) */
    g_last_freq[band_to_index(band)] = freq_khz;
    g_last_indx[band_to_index(band)] = index;
    osal_mutex_unlock(&g_lock);

    do_set_freq(freq_khz);
    fire_event(RADIO_EVENT_STATE, NULL);
}

/* 循环播放当前波段 preset, 每个频点停留 seconds 秒 */
void radio_preset_play(int seconds)
{
    stop_preset_play();
    /* 置"预置播放中"搜索状态，供 radio_is_ps()/UI 判断 */
    osal_mutex_lock(&g_lock);
    g_info.scan_type = RADIO_SCAN_PRESET;
    osal_mutex_unlock(&g_lock);

    if (!g_ps_done) {
        g_ps_done = osal_sem_create(0, 1);
        if (!g_ps_done) {
            mw_log_error("[radio] preset play sem create fail\n");
            return;
        }
    }
    g_ps_seconds = seconds;
    g_ps_run     = 1;
    g_ps_started = 1;
    if (mw_pthread_create("radio_ps", NULL, preset_play_thread) != 0) {
        g_ps_started = 0;
        g_ps_run     = 0;
        mw_log_error("[radio] preset play thread create fail\n");
    }
}

/* 停止 preset 循环播放 */
void radio_preset_stop(void)
{
    stop_preset_play();
}

/* ================= preset 管理 ================= */

/* 读取某波段 preset, 返回实际频点数 */
int radio_get_preset(radio_band_t band, int *out, int max)
{
    int idx = band_to_index(band);
    int n;
    if (idx < 0 || idx >= RADIO_BAND_COUNT || !out || max <= 0)
        return -EINVAL;
    osal_mutex_lock(&g_lock);
    n = g_preset_n[idx];
    if (n > max)
        n = max;
    memcpy(out, g_presets[idx], n * sizeof(int));
    osal_mutex_unlock(&g_lock);
    return n;
}

/* 写入某波段 preset 列表 */
int radio_set_preset(radio_band_t band, const int *freqs, int n)
{
    int idx = band_to_index(band);
    if (idx < 0 || idx >= RADIO_BAND_COUNT || (n > 0 && !freqs))
        return -EINVAL;
    osal_mutex_lock(&g_lock);
    set_preset_locked(band, freqs, n);
    osal_mutex_unlock(&g_lock);
    return 0;
}

/* 清空某波段 preset */
void radio_clear_preset(radio_band_t band)
{
    int idx = band_to_index(band);
    if (idx < 0 || idx >= RADIO_BAND_COUNT)
        return;
    osal_mutex_lock(&g_lock);
    g_preset_n[idx] = 0;
    osal_mutex_unlock(&g_lock);
}

/* 应用当前地区的默认预置到全部 8 个波段。
 * 首次启动/地区切换时用默认台兜底预置列表，避免空列表使上一台/下一台和预置播放失效。
 * 按频段范围生成可保证频点落在当前地区范围内；真实电台由 AS 搜台后覆盖。 */
void radio_apply_default_presets(void)
{
    int i, j;

    osal_mutex_lock(&g_lock);
    for (i = 0; i < RADIO_BAND_COUNT; i++) {
        int min, max, step;
        int def[PRESET_MAX_STATIONS];
        get_range(RADIO_BAND_IS_FM(i), &min, &max, &step);
        /* 在频段范围内均匀取 18 个频点作为默认槽位 */
        for (j = 0; j < DEFAULT_PRESET_N; j++)
            def[j] = min + j * ((max - min) / (DEFAULT_PRESET_N - 1));
        set_preset_locked(i, def, DEFAULT_PRESET_N);
    }
    osal_mutex_unlock(&g_lock);
}

/* 简单的行式持久化: 每行 "band, freq1,freq2,..." */
int radio_preset_save(const char *path)
{
    FILE *fp = fopen(path, "w");
    int i, j;
    if (!fp)
        return -1;
    for (i = 0; i < RADIO_BAND_COUNT; i++) {
        osal_mutex_lock(&g_lock);
        fprintf(fp, "%d,", i);
        for (j = 0; j < g_preset_n[i]; j++)
            fprintf(fp, "%d%s", g_presets[i][j], j < g_preset_n[i] - 1 ? "," : "");
        fprintf(fp, "\n");
        osal_mutex_unlock(&g_lock);
    }
    fclose(fp);
    return 0;
}

/* 从文件加载全部 preset; 文件格式与 radio_preset_save() 一致 */
int radio_preset_load(const char *path)
{
    FILE *fp = fopen(path, "r");
    char line[1024];
    if (!fp)
        return -1;
    osal_mutex_lock(&g_lock);
    memset(g_presets, 0, sizeof(g_presets));
    memset(g_preset_n, 0, sizeof(g_preset_n));
    while (fgets(line, sizeof(line), fp)) {
        int band, freqs[PRESET_MAX_STATIONS], n = 0;
        char *p = line;
        band = atoi(p);
        p = strchr(p, ',');
        if (!p || band < 0 || band >= RADIO_BAND_COUNT)
            continue;
        p++;
        while (n < PRESET_MAX_STATIONS) {
            freqs[n++] = atoi(p);
            p = strchr(p, ',');
            if (!p)
                break;
            p++;
        }
        set_preset_locked(band, freqs, n);
    }
    osal_mutex_unlock(&g_lock);
    fclose(fp);
    return 0;
}

/* 保存当前状态到文件(region/freq/band/index + 各波段 lastFreq/lastIndx)。
 * 重启后由 radio_state_load() 恢复上次电台。
 * 格式: 每行 "key=value"，与 radio_preset_save 的 "band,freq,..." 格式并存。 */
int radio_state_save(const char *path)
{
    FILE *fp;
    int i;

    if (!path)
        return -EINVAL;
    fp = fopen(path, "w");
    if (!fp)
        return -1;

    osal_mutex_lock(&g_lock);
    fprintf(fp, "region=%d\n", g_region);
    fprintf(fp, "band=%d\n", g_band);   /* 写编码值; 读侧同时兼容老文件的 0~7 槽位下标 */
    fprintf(fp, "freq=%d\n", g_info.freq);
    fprintf(fp, "index=%d\n", g_info.indexof);
    for (i = 0; i < RADIO_BAND_COUNT; i++)
        fprintf(fp, "last_freq_%d=%d\n", i, g_last_freq[i]);
    for (i = 0; i < RADIO_BAND_COUNT; i++)
        fprintf(fp, "last_indx_%d=%d\n", i, g_last_indx[i]);
    osal_mutex_unlock(&g_lock);

    fclose(fp);
    return 0;
}

/* 加载上次保存的状态; 文件不存在返回 -1(调用方忽略即可)。
 * 客户端在 radio_init() 成功后调用, 使 region/freq/band 及各波段记忆恢复到上次值。 */
int radio_state_load(const char *path)
{
    FILE *fp;
    char line[128];

    if (!path)
        return -EINVAL;
    fp = fopen(path, "r");
    if (!fp)
        return -1;

    osal_mutex_lock(&g_lock);
    while (fgets(line, sizeof(line), fp)) {
        char key[64];
        char *eq;
        int val, i;

        /* 按 '=' 拆分 "key=value", key 用字符串、value 用 atoi,
         * 避免 sscanf 复用一个 int 变量带来的歧义 */
        eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        strncpy(key, line, sizeof(key) - 1);
        key[sizeof(key) - 1] = '\0';
        val = atoi(eq + 1);

        if (!strcmp(key, "region")) {
            if (val >= 0 && val < RADIO_AREA_NUM)
                g_region = val;
        } else if (!strcmp(key, "band")) {
            int b = band_from_state_value(val);

            if (b >= 0)
                g_band = b;
            else
                mw_log_warn("[radio] state band=%d 非法(期望 FM1~FM4/AM1~AM4), 忽略\n", val);
        } else if (!strcmp(key, "freq")) {
            g_info.freq = val;
        } else if (!strcmp(key, "index")) {
            g_info.indexof = val;
        } else if (sscanf(key, "last_freq_%d", &i) == 1) {
            if (i >= 0 && i < RADIO_BAND_COUNT)
                g_last_freq[i] = val;
        } else if (sscanf(key, "last_indx_%d", &i) == 1) {
            if (i >= 0 && i < RADIO_BAND_COUNT)
                g_last_indx[i] = val;
        }
    }
    osal_mutex_unlock(&g_lock);
    fclose(fp);
    return 0;
}

/* ================= 查询 ================= */

/* 查询当前频率(KHz) */
int radio_get_freq(void)
{
    int f;
    osal_mutex_lock(&g_lock);
    f = g_info.freq;
    osal_mutex_unlock(&g_lock);
    return f;
}

/* 查询当前地区 */
int radio_get_region(void)
{
    int r;
    osal_mutex_lock(&g_lock);
    r = g_info.region;
    osal_mutex_unlock(&g_lock);
    return r;
}

/* 查询当前波段 */
int radio_get_band(void)
{
    int b;
    osal_mutex_lock(&g_lock);
    b = g_info.band;
    osal_mutex_unlock(&g_lock);
    return b;
}

/* 拷贝当前状态快照 */
void radio_get_info(radio_info_t *out)
{
    if (!out)
        return;
    osal_mutex_lock(&g_lock);
    *out = g_info;
    osal_mutex_unlock(&g_lock);
}

/* 查询当前地区 FM 频段范围(单位 KHz) */
void radio_get_fm_range(int *min, int *max, int *step)
{
    get_range(1, min, max, step);
}

/* 查询当前地区 AM 频段范围(单位 KHz) */
void radio_get_am_range(int *min, int *max, int *step)
{
    get_range(0, min, max, step);
}

/* ============ 搜索状态互斥查询 ============
 * 基于 g_info.scan_type 推导互斥的 isAs/isScan/isPs/isSeek 状态，
 * 保证任意时刻至多一个搜索在进行。 */

static int get_scan_type_locked(void)
{
    int t;
    osal_mutex_lock(&g_lock);
    t = g_info.scan_type;
    osal_mutex_unlock(&g_lock);
    return t;
}

/* AS 自动搜台进行中 */
bool radio_is_as(void)
{
    return get_scan_type_locked() == RADIO_SCAN_AS;
}

/* 手动搜索(边搜边播 SEEK_PLAY)进行中 */
bool radio_is_scan(void)
{
    return get_scan_type_locked() == RADIO_SCAN_PLAY;
}

/* 上下搜台(seek)进行中 */
bool radio_is_seek(void)
{
    int t = get_scan_type_locked();
    return t == RADIO_SCAN_UP || t == RADIO_SCAN_DOWN;
}

/* 预置循环播放(PS)进行中 */
bool radio_is_ps(void)
{
    return get_scan_type_locked() == RADIO_SCAN_PRESET;
}

/* 任意搜索进行中(AS|SCAN|SEEK|RDS); UI 据此显示"搜索中" */
bool radio_is_scanning(void)
{
    return get_scan_type_locked() != 0;
}

/* 注册/取消事件回调(cb 传 NULL 取消) */
void radio_set_callback(radio_event_cb_t cb, void *userdata)
{
    osal_mutex_lock(&g_lock);
    g_cb   = cb;
    g_cb_ud = userdata;
    osal_mutex_unlock(&g_lock);
}

#endif /* MW_RADIO_ENABLE */
