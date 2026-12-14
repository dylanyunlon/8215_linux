/*
 * dvr_mw.c --- BD USB-DVR(elene) 中间件实现(纯 C)
 *
 * 本文件负责协议解析、环形读、命令串行化与帧队列；视频输出经 hal_dvr。
 * 线程使用 OSAL，不直接依赖 pthread；不引用 libjpeg 或 C++。
 *
 * 线程模型:
 *   reader  线程: 独占 elene 读指针, 100KB 对齐环形读, 解析命令帧/JPEG 帧;
 *                 命令的下发也由它串行化(命令与读取共用读指针, 不能并发);
 *   decoder 线程: 从帧队列取完整 JPEG 交给 hal_dvr_submit 上屏。
 * 应用侧不要直接 read/write elene, 通过本接口注册生产通知并读取一致快照。
 *
 * 协议要点(与固件 all_win_app_dvr.h 对齐):
 *   elene 是个 ~900MB 的虚拟大文件; 读 100KB 块: 头两字节 0x55 0xAA = 命令回复,
 *   否则是 JPEG 预览帧(size 字段在偏移 0, JPEG 从偏移 17 起, 按 FFD9 倒搜定长);
 *   写 512 字节控制帧(0xAA55 头)发命令。读/写共用同一个文件指针, 故全部串行。
 */
#include "dvr_mw.h"

#if MW_DVR_ENABLE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdatomic.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/time.h>
#include <sys/types.h>

#include "dev_config.h"
#include "mw_log.h"
#include "mw_pthread.h"
#include "mw_lock.h"
#include "hal_dvr.h"

/* 预览像素格式取值必须在 dvr_mw.h(dvr_fmt_t) 与 hal_dvr.h(HAL_DVR_FMT_*) 两侧一致,
 * 否则 UI 取的像素排布会和 HAL 产出的不一致(错位即编译失败)。 */
_Static_assert(DVR_FMT_RGBA8888 == HAL_DVR_FMT_RGBA8888, "dvr fmt drift: RGBA8888");
_Static_assert(DVR_FMT_RGB888 == HAL_DVR_FMT_RGB888, "dvr fmt drift: RGB888");

static osal_mutex_t s_data_lock = OSAL_MUTEX_INIT;
static osal_mutex_t s_notify_lock = OSAL_MUTEX_INIT;
static dvr_changed_cb_t s_changed;
static void *s_changed_context;
static int s_completed_mode = -1;
void dvr_set_changed_callback(dvr_changed_cb_t callback, void *context)
{
    osal_mutex_lock(&s_notify_lock);
    s_changed = callback;
    s_changed_context = context;
    if (callback != NULL) {
        callback(DVR_CHANGED_STATUS, context);
    }
    osal_mutex_unlock(&s_notify_lock);
}
static void dvr_notify(unsigned changes)
{
    osal_mutex_lock(&s_notify_lock);
    if (s_changed != NULL) {
        s_changed(changes, s_changed_context);
    }
    osal_mutex_unlock(&s_notify_lock);
}

/* ================= 协议控制帧(与固件对齐, 512 字节) ================= */
typedef struct {
    uint16_t header_id;   /* 0xAA55 */
    uint16_t cmd_id;
    uint16_t cmd_par;
    uint16_t data_len;
    uint16_t checksum;
    uint8_t  trans_buf[DVR_TRANS_BUF_MAX];
} dvr_ctrl_if_t;

/* ================= 模块状态 ================= */
static _Atomic int      s_active = 0;
static _Atomic int      s_running = 0;
static int      s_fd = -1;
static char     s_elene[256];
static uint32_t s_file_size = 0;

/* ---- 命令队列(reader 线程出队后真正写 elene; 写与读共用指针, 必须串行) ---- */
#define DVR_CMD_QUEUE_LEN 16
typedef struct {
    uint16_t cmd;
    uint16_t par;
    uint8_t  plen;
    uint8_t  payload[8];   /* SET_TIME 等带数据的命令 */
} dvr_cmd_t;
static dvr_cmd_t    s_cq[DVR_CMD_QUEUE_LEN];
static int          s_cq_head = 0;
static int          s_cq_tail = 0;
static osal_mutex_t s_cq_lock = OSAL_MUTEX_INIT;
static volatile int s_need_send = 0;

/* ---- 帧队列: reader 入队原始 JPEG, decoder 出队解码(满则丢最旧, 保实时) ---- */
typedef struct { uint8_t* data; uint32_t len; } dvr_frame_t;
static dvr_frame_t  s_fq[DVR_QUEUE_LEN];
static int          s_fq_head = 0;
static int          s_fq_count = 0;
static osal_mutex_t s_fq_lock = OSAL_MUTEX_INIT;
static osal_sem_t*  s_fq_sem = NULL;   /* 计数信号量: 入队 post, 出队 wait */

/* ---- 最近一帧完整 JPEG(get_frame/snapshot 用; reader 覆写, 跨线程加锁读) ---- */
static uint8_t*     s_jpg_buf = NULL;
static uint32_t     s_jpg_len = 0;
static osal_mutex_t s_jpg_lock = OSAL_MUTEX_INIT;

static uint8_t*     s_blk_buf = NULL;   /* 100KB 读块 */

/* ---- 线程退出信号量(OSAL 建的是 detached 线程, 靠它收敛) ---- */
static osal_sem_t* s_reader_done  = NULL;
static osal_sem_t* s_decoder_done = NULL;

/* ---- 环形读对齐 ---- */
static uint32_t s_read_times = 0;
static uint8_t  s_round_flag = 0;

/* ---- 状态/命令/文件列表缓存(GET_STS/GET_ID/GET_LIST 回复填充) ---- */
static _Atomic int  s_view_mode = 0;            /* 0=前摄 1=后摄 */
static _Atomic int s_skip_jpeg = 0;   /* 取列表期间=1: 跳过 JPEG 只收响应 */
static int  s_boot_view_switched = 0;  /* 开机首个 start 只下发一次默认摄头 */
static _Atomic int s_sd = 0, s_rec = 0, s_lock = 0, s_sd_full = 0, s_sd_err = 0, s_mic = 0;
static _Atomic int s_rec_want = -1;           /* 录像意图去重: -1=未知 0=想停 1=想录 */
static char s_version[32] = {0};
static _Atomic int s_version_ready = 0;
static uint16_t s_file_count[DVR_MODE_NUM] = {0};
static dvr_file_t s_files[DVR_MODE_NUM][DVR_FILELIST_MAX];
static _Atomic int s_list_ready = 0;
static int  s_cur_mode = 0;
static _Atomic int  s_loop_min = 0;

/* ---- 统计 ---- */
static uint32_t s_cmd_frames = 0, s_jpg_frames = 0;
static _Atomic uint32_t s_decode_ok = 0, s_decode_fail = 0, s_bad_frames = 0;
static _Atomic uint32_t s_frame_seq = 0;
#if DVR_SLOT_VERIFY == 1
static uint32_t s_last_slot_off = 0;   /* 最近一次读取的格偏移(reader 线程私有) */
#elif DVR_SLOT_VERIFY == 2
static int      s_slot_wait = 0;       /* 未写完格的等待轮数(reader 线程私有) */
#endif

/* ---- 预览目标(由 dvr_set_preview 设定) ---- */
static int s_pv_x = 0, s_pv_y = 0, s_pv_w = 0, s_pv_h = 0;
static int s_pv_fmt = DVR_FMT_RGBA8888;

/* ================= 小工具 ================= */
static uint64_t dvr_now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000ULL + (uint64_t)tv.tv_usec / 1000ULL;
}

static void dvr_lseek(uint32_t offset) {
    if (s_fd >= 0) {
        lseek(s_fd, (off_t)offset, SEEK_SET);
    }
}

/* 探测某目录下是否有 elene(虚拟文件), 命中则记下完整路径 */
static int dvr_stat_elene(const char* dir) {
    char path[320];
    snprintf(path, sizeof(path), "%s/%s", dir, DVR_ELENE_NAME);
    if (access(path, F_OK) == 0) {
        strncpy(s_elene, path, sizeof(s_elene) - 1);
        s_elene[sizeof(s_elene) - 1] = 0;
        return 1;
    }
    return 0;
}

/* 候选挂载点: /media/udisk* 是 ATCMountService 的惯例, /media 兜底 */
static const char* const s_mount_cand[] = {
    "/media/udisk", "/media/udisk1", "/media/udisk2",
    "/media/udisk3", "/media/udisk4", "/media",
};
#define DVR_MOUNT_CAND_N ((int)(sizeof(s_mount_cand) / sizeof(s_mount_cand[0])))

static int dvr_locate_elene(void) {
    int i;
    int n = DVR_MOUNT_CAND_N;
    if (n > DVR_MOUNT_CAND_MAX) {
        n = DVR_MOUNT_CAND_MAX;   /* 允许 -D 收窄候选数 */
    }
    for (i = 0; i < n; i++) {
        if (dvr_stat_elene(s_mount_cand[i])) {
            return 1;
        }
    }
    return 0;
}

/* ================= 命令队列 ================= */
static void cq_push(uint16_t cmd, uint16_t par, const uint8_t* payload, uint8_t plen) {
    MW_MUTEX_GUARD(&s_cq_lock);
    {
        int next = (s_cq_tail + 1) % DVR_CMD_QUEUE_LEN;
        if (next == s_cq_head) {
            s_cq_head = (s_cq_head + 1) % DVR_CMD_QUEUE_LEN; /* 满: 丢最旧保最新 */
        }
        s_cq[s_cq_tail].cmd = cmd;
        s_cq[s_cq_tail].par = par;
        s_cq[s_cq_tail].plen = plen;
        if (plen > 0 && payload != NULL) {
            if (plen > sizeof(s_cq[s_cq_tail].payload)) {
                plen = (uint8_t)sizeof(s_cq[s_cq_tail].payload);
                s_cq[s_cq_tail].plen = plen;
            }
            memcpy(s_cq[s_cq_tail].payload, payload, plen);
        }
        s_cq_tail = next;
    }
}

static int cq_pop(dvr_cmd_t* out) {
    int ok = 0;
    MW_MUTEX_GUARD(&s_cq_lock);
    if (s_cq_head != s_cq_tail) {
        *out = s_cq[s_cq_head];
        s_cq_head = (s_cq_head + 1) % DVR_CMD_QUEUE_LEN;
        ok = 1;
    }
    return ok;
}

/* 发送一条命令(512 字节)。调用前已 dvr_seek_for_align。 */
static void dvr_send_data(void) {
    dvr_cmd_t c;
    dvr_ctrl_if_t ctrl;

    if (s_fd < 0) {
        s_need_send = 0;
        return;
    }
    if (!cq_pop(&c)) {
        s_need_send = 0;
        return;
    }
    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.header_id = DVR_CTRL_HEADER_ID;
    ctrl.cmd_id    = c.cmd;
    ctrl.cmd_par   = c.par;
    ctrl.data_len  = c.plen;
    ctrl.checksum  = 0;
    if (c.plen > 0) {
        memcpy(ctrl.trans_buf, c.payload, c.plen);
    }
    if (write(s_fd, &ctrl, DVR_CTRL_FRAME_LEN) != DVR_CTRL_FRAME_LEN) {
        mw_log_debug("dvr_mw: write cmd 0x%02x fail\n", c.cmd);
    }
    /* USB 大容量存储 + 摄像头二合一: 主机的 vfat 写会被缓存, 不 fsync 命令可能延迟/遗失
     * (表现为前后摄切换慢/失灵)。发完立即 flush, 让 512 字节命令立刻到固件。 */
    fsync(s_fd);
    {
        int more;
        MW_MUTEX_GUARD(&s_cq_lock);
        more = (s_cq_head != s_cq_tail) ? 1 : 0;
        s_need_send = more;   /* 还有待发, 下轮继续 */
    }
}

static int dvr_send_cmd_ex(uint16_t cmd_id, uint16_t cmd_par,
                           const uint8_t* payload, uint8_t plen) {
    if (s_fd < 0 || !s_active) {
        return -1;
    }
    cq_push(cmd_id, cmd_par, payload, plen);
    s_need_send = 1;
    return 0;
}

static int dvr_send_cmd(uint16_t cmd_id, uint16_t cmd_par) {
    return dvr_send_cmd_ex(cmd_id, cmd_par, NULL, 0);
}

/* ================= 命令回复解析(状态/版本/文件列表) ================= */
static void dvr_recv_cmd(const dvr_ctrl_if_t* p) {
    uint16_t par = p->cmd_par;
    unsigned changes = 0;
    osal_mutex_lock(&s_data_lock);

    switch (p->cmd_id) {
    case DVR_CTRL_GET_STS:
        /* bit0 SD, bit1 录像中, bit2 加锁, bit3 SD错, bit4 SD满, bit5 MIC。
         * 每个有效回包直接发布权威状态，不依赖 UI 周期请求凑足去抖样本。 */
        {
            int previous = (s_sd ? DVR_STS_SD : 0) | (s_rec ? DVR_STS_REC : 0) |
                           (s_lock ? DVR_STS_LOCK : 0) | (s_sd_err ? DVR_STS_SD_ERR : 0) |
                           (s_sd_full ? DVR_STS_SD_FULL : 0) | (s_mic ? DVR_STS_MIC : 0);
            int rec = (par & DVR_STS_REC) ? 1 : 0;
            if (previous != (par & (DVR_STS_SD | DVR_STS_REC | DVR_STS_LOCK |
                                   DVR_STS_SD_ERR | DVR_STS_SD_FULL | DVR_STS_MIC))) {
                changes |= DVR_CHANGED_STATUS;
            }
            if (s_rec_want < 0) {
                s_rec_want = rec;   /* 首次获知固件真实录像态即校正, 之后本机自维护 */
            }
            s_sd      = (par & DVR_STS_SD)      ? 1 : 0;
            s_lock    = (par & DVR_STS_LOCK)    ? 1 : 0;
            s_sd_err  = (par & DVR_STS_SD_ERR)  ? 1 : 0;
            s_sd_full = (par & DVR_STS_SD_FULL) ? 1 : 0;
            s_mic     = (par & DVR_STS_MIC)     ? 1 : 0;
            s_rec = rec;
        }
        break;

    case DVR_CTRL_GET_ID:
        {
            char buf[64];
            size_t len = p->data_len;
            if (len > sizeof(buf) - 1) {
                len = sizeof(buf) - 1;
            }
            memcpy(buf, p->trans_buf, len);
            buf[len] = 0;
            /* 收到过 GET_ID 回复即置 ready(哪怕内容空): 停止版本重发。
             * 内容非空且变化才更新版本 —— 空回复绝不清已设版本(否则重发死循环)。 */
            s_version_ready = 1;
            if (buf[0] != 0 && strcmp(s_version, buf) != 0) {
                changes |= DVR_CHANGED_STATUS;
                strncpy(s_version, buf, sizeof(s_version) - 1);
                s_version[sizeof(s_version) - 1] = 0;
                mw_log_debug("dvr_mw: GET_ID reply ver='%s'\n", buf);
            }
        }
        break;

    case DVR_CTRL_GET_LIST:
        /* 文件列表: 每项 6 字节(小端) idx(2B)+时间hash(4B), idx==0xFFFF 结束。
         * 回复 par 同请求 par: 照片 bit15, 后摄 bit14 -> bucket=mode。只清并重填该桶。 */
        {
            uint8_t* b;
            int32_t i, len;
            int term = 0;
            int mode;

            if (!s_skip_jpeg) {
                break;   /* 非取列表期间的 GET_LIST 回复是残留回声, 丢弃 */
            }
            b   = (uint8_t*)p->trans_buf;
            len = p->data_len;
            mode = (((par & DVR_FILE_JPG_BIT)  ? 2 : 0) |
                    ((par & DVR_FILE_BACK_BIT) ? 1 : 0));
            if (mode < 0 || mode >= DVR_MODE_NUM) {
                break;
            }
            if (mode != s_cur_mode) {
                break;
            }
            s_file_count[mode] = 0;
            for (i = 0; (i + 6) <= len && s_file_count[mode] < DVR_FILELIST_MAX; i += 6) {
                uint16_t idx = (uint16_t)(b[i] | (b[i + 1] << 8));
                uint32_t hash;
                dvr_file_t* f;
                if (idx == 0xFFFF) {
                    term = 1;
                    break;
                }
                hash = (uint32_t)(b[i + 2] | (b[i + 3] << 8) |
                                  (b[i + 4] << 16) | (b[i + 5] << 24));
                f = &s_files[mode][s_file_count[mode]++];
                f->file_no = idx;
                f->year = (uint16_t)(2000 + ((hash >> 26) & 0x3F));
                f->mon  = (uint16_t)((hash >> 22) & 0x0F);
                f->day  = (uint16_t)((hash >> 17) & 0x1F);
                f->hour = (uint16_t)((hash >> 12) & 0x1F);
                f->min  = (uint16_t)((hash >> 6) & 0x3F);
                f->sec  = (uint16_t)(hash & 0x3F);
                f->locked = (hash & 0x01) ? true : false;
                /* 文件名按 mode/加锁生成(展示用); file_no 才是给固件的号 */
                if (f->locked && mode < DVR_MODE_F_PHOTO) {
                    snprintf(f->name, sizeof(f->name), "LOCK%04u.avi", (unsigned)idx);
                } else if (mode >= DVR_MODE_F_PHOTO) {
                    snprintf(f->name, sizeof(f->name), "PICT%04u.jpg", (unsigned)idx);
                } else {
                    snprintf(f->name, sizeof(f->name), "MOVI%04u.avi", (unsigned)idx);
                }
                /* 前后摄后缀: MOVI0001.avi -> MOVI0001_F.avi / _R.avi */
                {
                    char* dot = strrchr(f->name, '.');
                    if (dot != NULL && strlen(f->name) + 3 < sizeof(f->name)) {
                        memmove(dot + 2, dot, strlen(dot) + 1);
                        dot[0] = '_';
                        dot[1] = (mode == DVR_MODE_R_VIDEO || mode == DVR_MODE_R_PHOTO) ? 'R' : 'F';
                    }
                }
            }
            s_cur_mode = mode;
            s_list_ready = 1;
            s_completed_mode = mode;
            changes |= DVR_CHANGED_LIST | DVR_CHANGED_STATUS;
            s_skip_jpeg = 0;   /* 列表已收到, 恢复 JPEG 解码 */
            mw_log_debug("dvr_mw: GET_LIST reply len=%d par=0x%x count=%u term=%d mode=%d\n",
                         (int)len, par, (unsigned)s_file_count[mode], term, mode);
        }
        break;

    case DVR_CTRL_SENSOR_SEL:
        /* SENSOR_SEL(0x22)回包的 par 不是干净的 0/1 摄头号, 拿来写 view_mode 会把焦点带偏;
         * 以 ANDROID_VIEW 回包为准。 */
        break;

    case DVR_CTRL_ANDROID_VIEW:
        if (s_view_mode != (par & 0x0F)) {
            changes |= DVR_CHANGED_STATUS;
        }
        s_view_mode = par & 0x0F;   /* 设备回包确认当前摄头(权威) */
        break;

    default:
        break;
    }
    osal_mutex_unlock(&s_data_lock);
    if (changes != 0) {
        dvr_notify(changes);
    }
}

/* ================= 网格步进定位 =================
 * 命令发送与每帧读取都经此步进(seek 后再写/读 512B 对齐命令块), 指向一致才能被设备拾取。
 * wrap: round_flag=1、read_times 归 0, 本格落 30MB 锚块(offset=100*STEP)后继续递增扫描活动区。 */
static uint32_t dvr_seek_for_align(void) {
    uint32_t limit = s_round_flag ? (s_file_size / 3) : s_file_size;
    uint32_t offset = s_read_times * DVR_SEEK_STEP;

    if (offset + DVR_SEEK_STEP >= limit) {
        s_round_flag = 1;
        s_read_times = 0;
        offset = 100 * DVR_SEEK_STEP;
        dvr_lseek(offset);
    } else {
        dvr_lseek(offset);
        s_read_times++;
    }
    return offset;   /* 本格绝对偏移，供槽位复核使用 */
}

/* ================= 帧队列 ================= */
static void fq_push(const uint8_t* data, uint32_t len) {
    MW_MUTEX_GUARD(&s_fq_lock);
    if (s_fq_count >= DVR_QUEUE_LEN) {
        free(s_fq[s_fq_head].data);   /* 满则丢最旧, 保实时 */
        s_fq[s_fq_head].data = NULL;
        s_fq[s_fq_head].len = 0;
        s_fq_head = (s_fq_head + 1) % DVR_QUEUE_LEN;
        s_fq_count--;
    }
    {
        int slot = (s_fq_head + s_fq_count) % DVR_QUEUE_LEN;
        s_fq[slot].data = (uint8_t*)malloc(len);
        if (s_fq[slot].data != NULL) {
            memcpy(s_fq[slot].data, data, len);
            s_fq[slot].len = len;
            s_fq_count++;
        }
    }
    if (s_fq_sem) {
        osal_sem_post(s_fq_sem);
    }
}

static void fq_clear(void) {
    MW_MUTEX_GUARD(&s_fq_lock);
    {
        int i;
        for (i = 0; i < s_fq_count; i++) {
            int slot = (s_fq_head + i) % DVR_QUEUE_LEN;
            free(s_fq[slot].data);
            s_fq[slot].data = NULL;
            s_fq[slot].len = 0;
        }
        s_fq_head = 0;
        s_fq_count = 0;
    }
}

/* 出队(等 timeout_ms)。有帧返回 1 并填 *out; 超时/停止返回 0。 */
static int fq_pop(dvr_frame_t* out, uint32_t timeout_ms) {
    if (s_fq_sem == NULL) {
        return 0;
    }
    if (osal_sem_timedwait(s_fq_sem, timeout_ms) != OSAL_OK) {
        return 0;
    }
    MW_MUTEX_GUARD(&s_fq_lock);
    if (s_fq_count <= 0) {
        return 0;
    }
    *out = s_fq[s_fq_head];
    s_fq[s_fq_head].data = NULL;   /* 防该槽复用/清理时 double-free */
    s_fq[s_fq_head].len = 0;
    s_fq_head = (s_fq_head + 1) % DVR_QUEUE_LEN;
    s_fq_count--;
    return 1;
}

/* ================= 解析一帧(命令 or JPEG), 返回 0=有完整 JPEG 待解码 ================= */
static int dvr_get_pic(void) {
    ssize_t nb;
    uint32_t jpg_size;
    uint32_t actual;
    int32_t i;
    uint32_t found = 0;

#if DVR_SLOT_VERIFY == 1
    s_last_slot_off = dvr_seek_for_align();   /* 记录本格偏移，供复核使用 */
#else
    (void)dvr_seek_for_align();
#endif
    nb = read(s_fd, s_blk_buf, DVR_BLK_SIZE);
    if (nb != (ssize_t)DVR_BLK_SIZE) {
        return -1;
    }

    if (s_blk_buf[0] == 0x55 && s_blk_buf[1] == 0xAA) {
        s_cmd_frames++;
        dvr_recv_cmd((const dvr_ctrl_if_t*)s_blk_buf);
        return -1;
    }

    jpg_size = *(uint32_t*)s_blk_buf;
    if (jpg_size < DVR_JPG_MIN || jpg_size > DVR_JPG_MAX) {
        /* size 字段可能为 0 或无效；偏移 17 以 FF D8 开头时按有效帧处理，
         * 由 FFD9 确定长度；否则视为空隙或未写区，丢弃并跳过。 */
        if (s_blk_buf[DVR_JPG_OFFSET] == 0xFF && s_blk_buf[DVR_JPG_OFFSET + 1] == 0xD8) {
            jpg_size = 0;
        } else {
            if ((s_bad_frames++ % 1000) == 0) {
                mw_log_debug("dvr_mw: bad size 0x%x (hdr=%02x%02x%02x%02x)\n", jpg_size,
                             s_blk_buf[0], s_blk_buf[1], s_blk_buf[2], s_blk_buf[3]);
            }
            dvr_lseek((uint32_t)lseek(s_fd, 0, SEEK_CUR) + DVR_BAD_SKIP);
            return -1;
        }
    }

    /* JPEG 从偏移 17 起。加锁: s_jpg_buf 会被 dvr_get_frame/snapshot 跨线程读取,
     * 必须等本帧拼完(含 FFD9 定长)后才对外可见。 */
    MW_MUTEX_GUARD(&s_jpg_lock);
    memcpy(s_jpg_buf, s_blk_buf + DVR_JPG_OFFSET, DVR_BLK_SIZE - DVR_JPG_OFFSET);
    if (s_jpg_buf[0] != 0xFF || s_jpg_buf[1] != 0xD8) {
        if ((s_bad_frames++ % 1000) == 0) {
            mw_log_debug("dvr_mw: no FFD8, hdr=%02x%02x size=0x%x\n",
                         s_jpg_buf[0], s_jpg_buf[1], jpg_size);
        }
        dvr_lseek((uint32_t)lseek(s_fd, 0, SEEK_CUR) + DVR_BAD_SKIP);
        return -1;
    }
    /* 只有帧尾落在下一块时才需要补读；否则首块已包含整帧，补读会浪费 I/O。
     * FFD9 的搜索范围仍是首块有效数据。 */
    if (jpg_size > (uint32_t)(DVR_BLK_SIZE - DVR_JPG_OFFSET)) {
        if (read(s_fd, s_blk_buf + 512, jpg_size) != (ssize_t)jpg_size) {
            mw_log_debug("dvr_mw: short read let %d\n", (int)jpg_size);
            return -1;
        }
        memcpy(s_jpg_buf + (DVR_BLK_SIZE - DVR_JPG_OFFSET), s_blk_buf + 512, jpg_size);
    }

    /* 倒搜 FF D9 定真实长度。搜索范围用首块全数据做上限(而非帧头 jpg_size):
     * 若帧头 jpg_size < 真实帧长, 按 jpg_size 截断会搜不到 EOI -> premature/花条。 */
    actual = (DVR_BLK_SIZE - DVR_JPG_OFFSET);
    if (jpg_size > (DVR_BLK_SIZE - DVR_JPG_OFFSET)) {
        actual = (DVR_BLK_SIZE - DVR_JPG_OFFSET) + jpg_size;
    }
    for (i = (int32_t)actual - 2; i >= 0; i--) {
        if (s_jpg_buf[i] == 0xFF && s_jpg_buf[i + 1] == 0xD9) {
            found = (uint32_t)i;
            break;
        }
    }
    if (found != 0) {
        s_jpg_len = found + 2;
        /* EOI 距帧头过近说明命中的是空隙/脏数据中的 FF D9，不是完整帧；丢弃。 */
        if (s_jpg_len < DVR_JPG_MIN) {
            if ((s_bad_frames++ % 1000) == 0) {
                mw_log_debug("dvr_mw: EOI too early (len=%u), drop\n", (unsigned)s_jpg_len);
            }
            s_jpg_len = 0;
            return -1;
        }
    } else {
        /* FFD9 未找到: 帧不完整/损坏(摄像头正在写 / 截断)。整帧丢弃, 免得喂半截给解码器。 */
        s_jpg_len = 0;
        if ((s_bad_frames++ % 1000) == 0) {
            mw_log_debug("dvr_mw: no FFD9, frame incomplete (drop), size=0x%x\n", jpg_size);
        }
        return -1;
    }
    s_jpg_frames++;
    return 0;
}

/* 预览诊断开关，默认关闭：
 *   DVR_HOLD=<n>       前 n 帧正常上屏，之后停止送解码器；
 *   DVR_DUMP_DIR=<dir> 将前 DVR_DUMP_MAX 帧 JPEG 落盘，目录须预先存在。
 */
#ifndef DVR_DUMP_MAX
#define DVR_DUMP_MAX 100
#endif
static int          s_hold_frames = -2;   /* -2=环境变量还没读 */
static uint32_t     s_fed_total = 0;
static const char*  s_dump_dir = NULL;
static uint32_t     s_dump_n = 0;
static int          s_dump_enabled = 0;

static void debug_knobs_init(void) {
    const char* e;

    s_hold_frames = -1;
    s_dump_dir = NULL;
    s_dump_enabled = 0;

    e = getenv("DVR_HOLD");
    if (e != NULL && e[0] != 0) {
        s_hold_frames = atoi(e);
        mw_log_debug("dvr_mw: DVR_HOLD=%d -> 前 %d 帧正常上屏, 之后停喂(overlay 停在最后一帧)\n",
                     s_hold_frames, s_hold_frames);
    }
    e = getenv("DVR_DUMP_DIR");
    if (e != NULL && e[0] != 0) {
        s_dump_dir = e;
        s_dump_enabled = 1;
        mw_log_debug("dvr_mw: DVR_DUMP_DIR=%s -> 落盘前 %d 帧\n", s_dump_dir, DVR_DUMP_MAX);
    }
}

/* 把这一帧原样落盘(仅调试)。写不进去就一直关掉, 不干扰取流。 */
static void dump_frame(const uint8_t* data, uint32_t len) {
    char path[320];
    int fd;

    if (s_dump_n >= DVR_DUMP_MAX) {
        s_dump_enabled = 0;
        mw_log_debug("dvr_mw: dump done, %u frames in %s\n", (unsigned)s_dump_n, s_dump_dir);
        return;
    }
    snprintf(path, sizeof(path), "%s/f%05u.jpg", s_dump_dir, (unsigned)s_dump_n);
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        s_dump_enabled = 0;
        mw_log_warn("dvr_mw: dump dir %s not writable (%s), dump off\n",
                    s_dump_dir, strerror(errno));
        return;
    }
    if (write(fd, data, len) == (ssize_t)len) {
        s_dump_n++;
    }
    close(fd);
}

/* ================= 解码线程: 出队 -> HAL 上屏 ================= */
static void* dvr_decoder_thread(void* arg) {
    uint64_t pts = 0;
    (void)arg;

    debug_knobs_init();

    while (s_running) {
        dvr_frame_t fr;
        int r;

        if (!fq_pop(&fr, 200)) {
            continue;   /* 超时: 回环检查 s_running */
        }
        if (s_hold_frames >= 0 && s_fed_total >= (uint32_t)s_hold_frames) {
            free(fr.data);
            continue;   /* DVR_HOLD: 冻结画面(不喂解码器), overlay 停在最后一帧 */
        }
        s_fed_total++;
        if (s_dump_enabled) {
            dump_frame(fr.data, fr.len);
        }
        r = hal_dvr_submit(fr.data, fr.len, pts);
        pts += 33333;
        if (r == 0) {
            s_frame_seq++;
            s_decode_ok++;
            dvr_notify(DVR_CHANGED_FRAME);
        } else {
            s_decode_fail++;
        }
        free(fr.data);
    }
    if (s_decoder_done) {
        osal_sem_post(s_decoder_done);
    }
    mw_log_debug("dvr_mw: decoder thread exit\n");
    return NULL;
}

/* ================= reader 线程 ================= */
#define DVR_WARMUP_SCAN 100   /* 冷启动前 ~30MB 历史区只推指针不解码, 消抖 */

#if DVR_SLOT_VERIFY == 1
/* 复核当前格是否仍在写入：隔一段时间从同一偏移重读并比较字节。
 * 返回 1=内容仍在变化(丢帧)，0=稳定(放行)。
 * 仅在 FFD9 定长成功且整帧落在首块内时调用。 */
static int dvr_slot_changing(void) {
    uint8_t  hdr[DVR_JPG_OFFSET];
    uint32_t chk = (uint32_t)DVR_JPG_OFFSET + s_jpg_len;

    if (chk > (uint32_t)DVR_BLK_SIZE) {
        return 0;   /* 跨块帧(极少): 首块已被补读覆写, 不复核 */
    }
    memcpy(hdr, s_blk_buf, DVR_JPG_OFFSET);
    osal_delay_us(DVR_VERIFY_DELAY_US);
    dvr_lseek(s_last_slot_off);
    if (read(s_fd, s_blk_buf, chk) != (ssize_t)chk) {
        return 0;   /* 读不回来: 不因偶发 I/O 抖动丢帧 */
    }
    if (memcmp(hdr, s_blk_buf, DVR_JPG_OFFSET) != 0) {
        return 1;                       /* 连块头都换了 */
    }
    return (memcmp(s_jpg_buf, s_blk_buf + DVR_JPG_OFFSET, s_jpg_len) != 0) ? 1 : 0;
}
#elif DVR_SLOT_VERIFY == 2
/* 读前避让：探下一格是否为空，判断固件是否已经写完当前格。
 * 当前格本身为空或尚未写入时不等待；下一格为空则当前格可能仍在写，
 * 最多等待 DVR_SLOT_WAIT_MAX 轮，超时后照常读取。
 * 返回 1=可以读，0=继续等待。 */
#define DVR_SLOT_WAIT_MAX 20   /* 最多等待 20 轮(×2ms)；超时后照读，避免停住预览 */

static int dvr_slot_written_checked(void) {
    uint8_t  probe[512];
    uint32_t limit = s_round_flag ? (s_file_size / 3) : s_file_size;
    uint32_t cur   = s_read_times * DVR_SEEK_STEP;
    uint32_t next  = cur + DVR_SEEK_STEP;

    if (cur + sizeof(probe) > s_file_size) {
        return 1;
    }
    dvr_lseek(cur);   /* 前置: 本格自己有内容吗? */
    if (read(s_fd, probe, sizeof(probe)) != (ssize_t)sizeof(probe)) {
        return 1;
    }
    if (!((probe[0] == 0x55 && probe[1] == 0xAA) ||
          (probe[DVR_JPG_OFFSET] == 0xFF && probe[DVR_JPG_OFFSET + 1] == 0xD8))) {
        return 1;   /* 本格空白/未写: 不等(交给 dvr_get_pic 照旧快跳过) */
    }
    if (next + DVR_SEEK_STEP >= limit) {
        return 1;   /* 本格读完就要 wrap 了: 下一格是 100*STEP 的锚块, 那边一定有内容 */
    }
    if (next + sizeof(probe) > s_file_size) {
        return 1;   /* 探不到: 不拦 */
    }
    dvr_lseek(next);
    if (read(s_fd, probe, sizeof(probe)) != (ssize_t)sizeof(probe)) {
        return 1;   /* 探针读失败: 不拦(宁可照读一次, 也别把预览停住) */
    }
    if (probe[0] == 0x55 && probe[1] == 0xAA) {
        return 1;   /* 命令帧: 这格写过 */
    }
    if (probe[DVR_JPG_OFFSET] == 0xFF && probe[DVR_JPG_OFFSET + 1] == 0xD8) {
        return 1;   /* 有 JPEG 头: 这格写过 */
    }
    return 0;   /* 空白: 本格还没写完, 再等等 */
}
#endif /* DVR_SLOT_VERIFY */

/* 读指针是否仍在"历史区"(冷启动尚未扫到实时写区) */
static int dvr_scanning_history(void) {
    return (s_round_flag == 0 && s_read_times < DVR_WARMUP_SCAN) ? 1 : 0;
}

static void dvr_sample_status(uint64_t now, uint64_t *next)
{
    if (now >= *next) {
        dvr_req_status();
        *next = now + 500;
    }
}

static void* dvr_reader_thread(void* arg) {
    uint64_t last = 0;
    uint32_t cmd_probe = 0;
    uint32_t ver_retry = 0;
    uint64_t next_status = 0;
    (void)arg;

    while (s_running) {
        dvr_sample_status(osal_tick_ms(), &next_status);
        if (s_need_send) {
            (void)dvr_seek_for_align();
            dvr_send_data();
        }
        if (s_skip_jpeg) {
            /* 取列表期间跳过 JPEG, 专注收 GET_LIST 回复: 每轮读一格, 遇命令帧即解析。 */
            (void)dvr_seek_for_align();
            if (read(s_fd, s_blk_buf, DVR_BLK_SIZE) == (ssize_t)DVR_BLK_SIZE &&
                s_blk_buf[0] == 0x55 && s_blk_buf[1] == 0xAA) {
                dvr_recv_cmd((const dvr_ctrl_if_t*)s_blk_buf);
            }
            if (s_list_ready) {
                s_skip_jpeg = 0;
            }
            osal_delay_us(2000);
            continue;
        }

        /* 每 ~32 轮探一次命令区(offset 0): 固件把 GET_ID/GET_STS/GET_LIST 的回复写在命令区,
         * 正常网格扫描不一定命中。 */
        if ((cmd_probe++ % 32) == 0) {
            dvr_lseek(0);
            if (read(s_fd, s_blk_buf, DVR_BLK_SIZE) == (ssize_t)DVR_BLK_SIZE &&
                s_blk_buf[0] == 0x55 && s_blk_buf[1] == 0xAA) {
                dvr_recv_cmd((const dvr_ctrl_if_t*)s_blk_buf);
            }
        }
        /* 版本号未获取前周期重发 GET_ID(收到任何 GET_ID 回复即停) */
        if (!s_version_ready && (ver_retry++ % 60) == 0) {
            dvr_send_cmd(DVR_CTRL_GET_ID, 0);
        }

#if DVR_SLOT_VERIFY == 2
        /* 当前格尚未写完时原地等待，判据见 dvr_slot_written_checked() */
        if (!dvr_slot_written_checked() && s_slot_wait < DVR_SLOT_WAIT_MAX) {
            s_slot_wait++;
            osal_delay_us(2000);
            continue;
        }
        if (s_slot_wait >= DVR_SLOT_WAIT_MAX) {
            mw_log_debug("dvr_mw: slot 0x%x still not written after %dms, read anyway\n",
                         (unsigned)(s_read_times * DVR_SEEK_STEP),
                         (int)(DVR_SLOT_WAIT_MAX * 2));
        }
        s_slot_wait = 0;
#endif

        if (dvr_get_pic() == 0) {
            if (dvr_scanning_history()) {
                continue;   /* 历史区: 只推指针, 不解码 */
            }
#if DVR_SLOT_VERIFY == 1
            /* 当前格仍在变化时丢帧，避免半新半旧的拼接帧上屏 */
            if (dvr_slot_changing()) {
                if ((s_bad_frames++ % 100) == 0) {
                    mw_log_debug("dvr_mw: slot 0x%x still being written, drop\n",
                                 (unsigned)s_last_slot_off);
                }
                s_jpg_len = 0;
                continue;
            }
#endif
            fq_push(s_jpg_buf, s_jpg_len);
            osal_delay_us(2000);
        }

        /* 每 2 秒打印一次统计, 便于定位断点 */
        if (last == 0) {
            last = dvr_now_ms();
        } else if (dvr_now_ms() - last >= 2000) {
            last = dvr_now_ms();
            mw_log_debug("dvr_mw: [stat] cmd=%u jpg=%u ok=%u fail=%u bad=%u len=%u\n",
                         (unsigned)s_cmd_frames, (unsigned)s_jpg_frames,
                         (unsigned)s_decode_ok, (unsigned)s_decode_fail,
                         (unsigned)s_bad_frames, (unsigned)s_jpg_len);
        }
    }
    if (s_reader_done) {
        osal_sem_post(s_reader_done);
    }
    mw_log_debug("dvr_mw: reader thread exit\n");
    return NULL;
}

/* ================= 对外接口 ================= */

int dvr_detect(void) {
    return dvr_locate_elene();
}

int dvr_is_active(void) {
    return s_active;
}

int dvr_init(void) {
    int fd;

    if (s_active) {
        return 0;
    }
    s_elene[0] = 0;
    if (!dvr_locate_elene() || s_elene[0] == 0) {
        mw_log_warn("dvr_mw: %s not found on any mount point\n", DVR_ELENE_NAME);
        return -1;
    }
    fd = open(s_elene, O_RDWR);
    if (fd < 0) {
        mw_log_warn("dvr_mw: open %s fail: %s\n", s_elene, strerror(errno));
        return -1;
    }
    s_fd = fd;
    s_file_size = (uint32_t)lseek(fd, 0, SEEK_END);
    lseek(fd, 0, SEEK_SET);

    /* blk 缓冲要容下 DVR_JPG_OFFSET 起的首块 + 补读的 jpg_size(<=DVR_JPG_MAX) 到 blk+512 */
    s_blk_buf = (uint8_t*)malloc(DVR_BLK_SIZE + 512 + DVR_JPG_MAX);
    s_jpg_buf = (uint8_t*)malloc(DVR_BLK_SIZE + DVR_JPG_BUF_MAX);
    if (s_blk_buf == NULL || s_jpg_buf == NULL) {
        dvr_deinit();
        return -2;
    }
    s_fq_sem = osal_sem_create(0, DVR_QUEUE_LEN);
    if (s_fq_sem == NULL) {
        dvr_deinit();
        return -2;
    }
    memset(s_files, 0, sizeof(s_files));
    memset(s_file_count, 0, sizeof(s_file_count));
    s_read_times = 0;
    s_round_flag = 0;
#if DVR_SLOT_VERIFY == 2
    s_slot_wait = 0;
#endif
    s_active = 1;
    s_running = 0;
    s_frame_seq = 0;
    s_version_ready = 0;
    s_boot_view_switched = 0;
    mw_log_info("dvr_mw: init ok, elene=%s size=%u\n", s_elene, (unsigned)s_file_size);
    dvr_notify(DVR_CHANGED_STATUS);
    return 0;
}

void dvr_deinit(void) {
    dvr_stop();
    hal_dvr_close();
    if (s_fq_sem) {
        osal_sem_delete(s_fq_sem);
        s_fq_sem = NULL;
    }
    if (s_fd >= 0) {
        close(s_fd);
        s_fd = -1;
    }
    if (s_blk_buf) {
        free(s_blk_buf);
        s_blk_buf = NULL;
    }
    if (s_jpg_buf) {
        free(s_jpg_buf);
        s_jpg_buf = NULL;
    }
    s_jpg_len = 0;
    s_active = 0;
    dvr_notify(DVR_CHANGED_STATUS);
}

int dvr_set_preview(int x, int y, int w, int h, dvr_fmt_t fmt) {
    int was_running = s_running;

    if (w <= 0 || h <= 0) {
        return -1;
    }
    if (s_pv_x == x && s_pv_y == y && s_pv_w == w && s_pv_h == h && s_pv_fmt == (int)fmt) {
        return 0;
    }
    s_pv_x = x;
    s_pv_y = y;
    s_pv_w = w;
    s_pv_h = h;
    s_pv_fmt = (int)fmt;

    /* 预览尺寸变了: 若在跑, 先停流水线, 重开 HAL, 再起流水线 */
    if (was_running) {
        dvr_stop();
    }
    hal_dvr_close();
    if (hal_dvr_open(x, y, w, h, (int)fmt) != 0) {
        mw_log_warn("dvr_mw: hal_dvr_open(%d,%d,%d,%d,%d) fail\n", x, y, w, h, (int)fmt);
        return -2;
    }
    if (was_running) {
        return dvr_start();
    }
    return 0;
}

int dvr_start(void) {
    if (!s_active) {
        return -1;
    }
    if (s_running) {
        return 0;
    }
    /* 不重置 s_read_times/s_round_flag: 跨 stop/start 保留读指针,
     * 避免每次回预览都从文件起点(最旧帧)开始 -> "回放前面几帧历史画面"。 */

    if (hal_dvr_start() != 0) {
        mw_log_warn("dvr_mw: hal_dvr_start fail\n");
        return -2;
    }

    /* 开机首启: 主动切到默认摄头(后摄)。没有"查询当前摄头"命令, 焦点与画面对齐只能靠
     * 先下发 VIEW_SWITCH 让固件固定到默认视图, 并同步置 s_view_mode。仅首次 start 生效。 */
    if (!s_boot_view_switched) {
        s_boot_view_switched = 1;
        s_view_mode = 0;
        dvr_send_cmd(DVR_CTRL_ANDROID_VIEW, (uint16_t)s_view_mode);
    }

    fq_clear();

    s_reader_done = osal_sem_create(0, 1);
    s_decoder_done = osal_sem_create(0, 1);
    if (s_reader_done == NULL || s_decoder_done == NULL) {
        mw_log_error("dvr_mw: exit sem create fail\n");
        return -2;
    }
    s_running = 1;
    if (mw_pthread_create("dvr_dec", NULL, dvr_decoder_thread) != 0 ||
        mw_pthread_create("dvr_rd", NULL, dvr_reader_thread) != 0) {
        s_running = 0;
        osal_sem_post(s_fq_sem);   /* 唤醒可能阻塞在出队的解码线程 */
        mw_log_error("dvr_mw: thread create fail\n");
        return -2;
    }
    mw_log_info("dvr_mw: start (read+decode 并行)\n");
    dvr_notify(DVR_CHANGED_STATUS);
    return 0;
}

int dvr_stop(void) {
    if (!s_active) {
        return 0;
    }
    if (!s_running) {
        return 0;
    }
    s_running = 0;
    if (s_fq_sem) {
        osal_sem_post(s_fq_sem);   /* 唤醒阻塞在出队的解码线程, 让它看到 s_running=0 */
    }
    if (s_reader_done) {
        osal_sem_timedwait(s_reader_done, 2000);
        osal_sem_delete(s_reader_done);
        s_reader_done = NULL;
    }
    if (s_decoder_done) {
        osal_sem_timedwait(s_decoder_done, 2000);
        osal_sem_delete(s_decoder_done);
        s_decoder_done = NULL;
    }
    fq_clear();
    hal_dvr_stop();
    dvr_notify(DVR_CHANGED_STATUS);
    return 0;
}

int dvr_set_preview_visible(int on) {
    if (!s_active) {
        return -1;
    }
    /* 只是隐藏/显示图层: 解码线程继续跑, 回预览时不用重新起流水线(也就不会"回放旧帧")。 */
    hal_dvr_set_visible(on ? 1 : 0);
    return 0;
}

int dvr_get_frame(uint8_t* dst, uint32_t cap, uint32_t* out_len) {
    uint32_t n;
    if (!s_active || dst == NULL || cap == 0) {
        if (out_len) *out_len = 0;
        return -1;
    }
    MW_MUTEX_GUARD(&s_jpg_lock);
    n = (s_jpg_len < cap) ? s_jpg_len : cap;
    if (s_jpg_buf != NULL && n > 0) {
        memcpy(dst, s_jpg_buf, n);
    } else {
        n = 0;
    }
    if (out_len) *out_len = n;
    return (n > 0) ? 0 : -1;
}

int dvr_get_preview_rgba(uint8_t* dst, uint32_t stride, uint32_t w, uint32_t h) {
    if (dst == NULL) {
        return -1;
    }
    return hal_dvr_get_rgba(dst, stride, w, h);
}

uint32_t dvr_get_frame_seq(void) {
    return s_frame_seq;
}

int dvr_snapshot(const char* path) {
    int ok = 0;
    dvr_send_cmd(DVR_CTRL_SNAP, 0);
    MW_MUTEX_GUARD(&s_jpg_lock);
    if (path != NULL && s_jpg_buf != NULL && s_jpg_len > 0) {
        FILE* fp = fopen(path, "wb");
        if (fp != NULL) {
            size_t wr = fwrite(s_jpg_buf, 1, s_jpg_len, fp);
            fclose(fp);
            ok = (wr == s_jpg_len) ? 0 : -1;
        } else {
            ok = -1;
        }
    }
    return ok;
}

int dvr_record_start(const char* path) {
    (void)path;   /* 录像由固件写它自己的卡, 主机不存流 */
    if (s_rec_want == 1) {
        return 0;   /* 去重: 已在录不再发 */
    }
    s_rec_want = 1;
    return dvr_send_cmd(DVR_CTRL_REC_START, 0);
}

int dvr_record_stop(void) {
    if (s_rec_want == 0) {
        return 0;   /* 去重: 已停不再发 */
    }
    s_rec_want = 0;
    return dvr_send_cmd(DVR_CTRL_REC_STOP, 0);
}

int dvr_view_switch(int mode) {
    if (mode != 0 && mode != 1) {
        return -1;
    }
    s_view_mode = mode;
    dvr_notify(DVR_CHANGED_STATUS);
    return dvr_send_cmd(DVR_CTRL_ANDROID_VIEW, (uint16_t)mode);
}

int dvr_get_view_mode(void) {
    return s_view_mode;
}

int dvr_req_id(void) {
    return dvr_send_cmd(DVR_CTRL_GET_ID, 0);
}

int dvr_get_id(char* out, uint32_t size) {
    osal_mutex_lock(&s_data_lock);
    if (out != NULL && size > 0) {
        strncpy(out, s_version, size - 1);
        out[size - 1] = 0;
    }
    int result = s_version[0] ? 0 : -1;
    osal_mutex_unlock(&s_data_lock);
    return result;
}

int dvr_req_status(void) {
    return dvr_send_cmd(DVR_CTRL_GET_STS, 0);
}

static void dvr_status_unlocked(dvr_status_t* out) {
    int i;
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->online     = s_active ? true : false;
    out->running    = s_running ? true : false;
    out->view_mode  = s_view_mode;
    out->sd         = s_sd;
    out->rec        = s_rec;
    out->lock       = s_lock;
    out->sd_full    = s_sd_full;
    out->sd_err     = s_sd_err;
    out->mic        = s_mic;
    out->list_ready = s_list_ready ? true : false;
    for (i = 0; i < DVR_MODE_NUM; i++) {
        out->file_count[i] = s_file_count[i];
    }
    out->frame_seq   = s_frame_seq;
    out->decode_ok   = s_decode_ok;
    out->decode_fail = s_decode_fail;
    out->bad_frames  = s_bad_frames;
    out->loop_min    = s_loop_min;
    strncpy(out->version, s_version, sizeof(out->version) - 1);
    out->version[sizeof(out->version) - 1] = 0;
}

void dvr_get_status(dvr_status_t *out)
{
    osal_mutex_lock(&s_data_lock);
    dvr_status_unlocked(out);
    osal_mutex_unlock(&s_data_lock);
}
void dvr_copy_snapshot(dvr_status_t *status,
                       dvr_file_t files[DVR_MODE_NUM][DVR_FILELIST_MAX], int *mode)
{
    osal_mutex_lock(&s_data_lock);
    dvr_status_unlocked(status);
    if (files != NULL) {
        memcpy(files, s_files, sizeof(s_files));
    }
    if (mode != NULL) {
        *mode = s_completed_mode;
    }
    osal_mutex_unlock(&s_data_lock);
}

int dvr_get_list(int mode) {
    uint16_t par;
    if (mode < 0 || mode >= DVR_MODE_NUM) {
        return -1;
    }
    par = (uint16_t)DVR_MODE_PARAM(mode);
    osal_mutex_lock(&s_data_lock);
    s_list_ready = 0;
    s_cur_mode = mode;
    s_completed_mode = -1;
    s_file_count[mode] = 0;   /* 先清本桶, 回复前 UI 不显示残留 */
    s_skip_jpeg = 1;          /* 取列表期间跳过 JPEG, 专注收响应 */
    osal_mutex_unlock(&s_data_lock);
    return dvr_send_cmd(DVR_CTRL_GET_LIST, par);
}

int dvr_is_filelist_ready(void) {
    int ready = s_list_ready;
    s_list_ready = 0;   /* UI 轮询后清一次 */
    return ready;
}

void dvr_clear_skip_jpeg(void) {
    s_skip_jpeg = 0;   /* 超时无回复也只需恢复 JPEG; 读指针按网格自然推进 */
}

int dvr_get_file_count(int mode) {
    if (mode < 0 || mode >= DVR_MODE_NUM) {
        return 0;
    }
    osal_mutex_lock(&s_data_lock);
    int count = s_file_count[mode];
    osal_mutex_unlock(&s_data_lock);
    return count;
}

int dvr_get_file(int mode, uint16_t index, dvr_file_t* out) {
    if (out == NULL || mode < 0 || mode >= DVR_MODE_NUM) {
        return -1;
    }
    osal_mutex_lock(&s_data_lock);
    if (index >= s_file_count[mode]) {
        osal_mutex_unlock(&s_data_lock);
        return -1;
    }
    *out = s_files[mode][index];
    osal_mutex_unlock(&s_data_lock);
    return 0;
}

int dvr_pb_start(int mode, uint16_t index) {
    uint16_t par;
    if (mode < 0 || mode >= DVR_MODE_NUM) {
        return -1;
    }
    par = (uint16_t)(index | (uint16_t)DVR_MODE_PARAM(mode));
    return dvr_send_cmd(DVR_CTRL_PB_START, par);
}

int dvr_pb_pause(void) { return dvr_send_cmd(DVR_CTRL_PB_PAUSE, 0); }
int dvr_pb_stop(void)  { return dvr_send_cmd(DVR_CTRL_PB_STOP, 0); }
int dvr_pb_ff(void)    { return dvr_send_cmd(DVR_CTRL_PB_FF, 0); }
int dvr_pb_fb(void)    { return dvr_send_cmd(DVR_CTRL_PB_FB, 0); }

int dvr_set_loop_time(uint8_t min) {
    int r = dvr_send_cmd(DVR_CTRL_SET_REC_TIME, min);
    if (r == 0) {
        s_loop_min = min;
        dvr_notify(DVR_CHANGED_STATUS);
    }
    return r;
}

int dvr_format(void)         { return dvr_send_cmd(DVR_CTRL_FORMAT, 0); }
int dvr_restore_default(void){ return dvr_send_cmd(DVR_CTRL_DEFAULT, 0); }
int dvr_set_mic(uint8_t onoff)   { return dvr_send_cmd(DVR_CTRL_MIC_ON, onoff); }
int dvr_set_stamp(uint8_t onoff) { return dvr_send_cmd(DVR_CTRL_STAMP_ON, onoff); }

int dvr_del_file(int mode, uint16_t index) {
    uint16_t par;
    if (mode < 0 || mode >= DVR_MODE_NUM) {
        return -1;
    }
    par = (uint16_t)(index | (uint16_t)DVR_MODE_PARAM(mode));
    return dvr_send_cmd(DVR_CTRL_DEL_FILE, par);
}

int dvr_set_time(const struct tm* t) {
    uint8_t buf[6];
    if (t == NULL) {
        return -1;
    }
    /* trans_buf = 年月日时分秒(6 字节, 年取后两位)。协议暂无回包, 发送即返回。 */
    buf[0] = (uint8_t)((t->tm_year + 1900) % 100);
    buf[1] = (uint8_t)(t->tm_mon + 1);
    buf[2] = (uint8_t)t->tm_mday;
    buf[3] = (uint8_t)t->tm_hour;
    buf[4] = (uint8_t)t->tm_min;
    buf[5] = (uint8_t)t->tm_sec;
    return dvr_send_cmd_ex(DVR_CTRL_SET_TIME, 0, buf, sizeof(buf));
}

int dvr_get_tf_capacity(uint32_t* used_mb, uint32_t* total_mb) {
    if (used_mb)  *used_mb = 0;
    if (total_mb) *total_mb = 0;
    return -1;   /* 固件无容量命令; UI 显示 "--" */
}

void dvr_stats_reset(void) {
    MW_MUTEX_GUARD(&s_jpg_lock);
    s_cmd_frames = 0;
    s_jpg_frames = 0;
    s_decode_ok = 0;
    s_decode_fail = 0;
    s_bad_frames = 0;
}

#endif /* MW_DVR_ENABLE */
