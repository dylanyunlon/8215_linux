/*
 * hal_dvr_linux.cpp --- DVR 视频显示 HAL: 硬件 MJPEG 解码(directrender AVCodec)
 *
 * AC8215 的硬件 MJPEG 入口是 directrender 的 C++ 类 AVCodec
 * （mime "video/mjpeg"，内部走 OMX -> atcomxvdec -> /dev/jdec 硬解块）。
 * 本文件编进 lib_mw_vendor_hal.a，对外只暴露 extern "C" 的 hal_dvr_*。
 *
 * 喂帧契约:
 *   - 一个输入 buffer 放一整个 JPEG(FFD8..FFD9)，不切分、不带 padding；
 *   - 长度 <= codecBuffer->capacity()；
 *   - surface 按 JPEG 分辨率创建，再 configure(w,h,surface)；setWindow 指向 UI 预览矩形；
 *     解码结果由 vsink 直铺 v4l2 overlay。
 *   - 使用同步模式读取输出 buffer。
 *
 * 懒初始化: dvr_mw 的 dvr_set_preview() 只给出"预览矩形", 真实分辨率要等第一帧 JPEG
 * 到达(解析 SOF0/SOF1)才知道, 故 surface/decoder 在首帧 submit 时才创建。
 *
 * 编译裁剪: 全文件受 HAL_DVR_HW 包裹。=0 时本文件为空 TU(不需要 directrender 头),
 * 由 hal_dvr_sw.c 提供同符号(编进 lib_mw.a)。
 */
#include "hal_dvr.h"

#if HAL_DVR_HW

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <pthread.h>

/* avcodec.h 需要先于 atcsurface.h 引入，以获得 linux/types.h 中的基础类型。 */
#include <avcodec.h>
#include <atcsurface.h>

/* ---------------- 内部状态(单实例: 一个 DVR 通道) ---------------- */
static IAtcSurface* s_surf = NULL;
static AVCodec*     s_dec  = NULL;
static int          s_open = 0;
static int          s_started = 0;
static volatile int s_visible = 1;   /* 预览图层可见性: UI 线程写, 解码线程读(每帧重申) */

static int s_rect_x = 0, s_rect_y = 0, s_rect_w = 0, s_rect_h = 0;
static int s_fmt = 0;

static uint32_t s_surface_w = 0, s_surface_h = 0;

static hal_dvr_stats_t s_stats;

/* ---------------- JPEG SOF 解析(取宽高, 判定是否 baseline) ---------------- */
static uint32_t be16(const uint8_t* p) {
    return ((uint32_t)p[0] << 8) | (uint32_t)p[1];
}

/* 返回 1 并填出 w/h(仅认 SOF0/SOF1, 与 JDEC 硬解能力一致), 否则 0 */
static int jpeg_sof_dims(const uint8_t* jpg, uint32_t len, uint32_t* w, uint32_t* h) {
    uint32_t i = 2;   /* 跳过 SOI */
    if (jpg == NULL || len < 4 || jpg[0] != 0xFF || jpg[1] != 0xD8) {
        return 0;
    }
    while (i + 9 <= len) {
        uint8_t m;
        if (jpg[i] != 0xFF) {
            i++;
            continue;
        }
        m = jpg[i + 1];
        if (m == 0xFF) {         /* 填充 */
            i++;
            continue;
        }
        if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0x01) {
            i += 2;              /* 无长度字段的标记 */
            continue;
        }
        {
            uint32_t seg = be16(jpg + i + 2);
            if ((m >= 0xC0 && m <= 0xCF) && m != 0xC4 && m != 0xC8 && m != 0xCC) {
                /* SOFn: precision(1) height(2) width(2) components(1) */
                if (seg < 8 || i + 2 + seg > len) {
                    return 0;
                }
                *h = be16(jpg + i + 5);
                *w = be16(jpg + i + 7);
                return (*w > 0 && *h > 0) ? 1 : 0;
            }
            if (seg < 2) {
                return 0;
            }
            i += 2 + seg;
        }
    }
    return 0;
}

/* 把当前可见性作用到 surface 上。surface 还没建(首帧之前)就只记状态,
 * ensure_decoder() 建好后会再调一次。
 * hide()/show() 优先; 万一这版 libsurface_atc.so 没实现(返回非 0), 退化为把预览窗口
 * 挪到屏外(-w,-h) / 挪回原位 —— 不动 buffer/格式, 挪回来即刻恢复。 */
static void apply_visible(void) {
    if (s_surf == NULL) {
        return;
    }
    if (s_visible) {
        if (IAtcSurface_show(s_surf) != 0) {
            IAtcSurface_setWindow(s_surf, s_rect_x, s_rect_y, s_rect_w, s_rect_h);
        }
    } else {
        if (IAtcSurface_hide(s_surf) != 0) {
            IAtcSurface_setWindow(s_surf, -s_rect_w, -s_rect_h, s_rect_w, s_rect_h);
        }
    }
}

/* ---------------- 懒初始化: 首帧到达时按 JPEG 分辨率建 surface + decoder ---------------- */
static int ensure_decoder(const uint8_t* jpg, uint32_t len) {
    uint32_t w = 0, h = 0;
    int ret;

    if (s_dec != NULL && s_surf != NULL) {
        return 0;
    }
    if (!jpeg_sof_dims(jpg, len, &w, &h)) {
        return -1;
    }

    s_surf = atc_createsurface(ATCSURF_TYPE_DEFAULT, (int32_t)w, (int32_t)h,
                               ATC_PIX_FMT_NV12M_PRIVATE1);
    if (s_surf == NULL) {
        return -1;
    }
    IAtcSurface_setLayerZOrder(s_surf, 3);
    IAtcSurface_setWindow(s_surf, s_rect_x, s_rect_y, s_rect_w, s_rect_h);
    apply_visible();   /* 建 surface 前若已被隐藏(进设置页时取流还在跑), 别闪一下 */
    s_surface_w = w;
    s_surface_h = h;

    s_dec = AVCodec::CreateByType("video/mjpeg");
    if (s_dec == NULL) {
        IAtcSurface_release(s_surf);
        s_surf = NULL;
        return -1;
    }
    ret = s_dec->configure(w, h, s_surf);
    if (ret != 0) {
        delete s_dec;
        s_dec = NULL;
        IAtcSurface_release(s_surf);
        s_surf = NULL;
        return -1;
    }
    /* 同步模式：由调用方通过 dequeueOutputBuffer 主动取输出。 */
    ret = s_dec->start();
    if (ret != 0) {
        s_dec->release();
        delete s_dec;
        s_dec = NULL;
        IAtcSurface_release(s_surf);
        s_surf = NULL;
        return -1;
    }
    printf("[dvr_hal] hw mjpeg decoder up: %ux%u -> window %d,%d %dx%d\n",
           (unsigned)w, (unsigned)h, s_rect_x, s_rect_y, s_rect_w, s_rect_h);
    return 0;
}

static void teardown(void) {
    if (s_dec != NULL) {
        s_dec->stop();
        s_dec->release();
        delete s_dec;
        s_dec = NULL;
    }
    if (s_surf != NULL) {
        IAtcSurface_release(s_surf);
        s_surf = NULL;
    }
    s_surface_w = s_surface_h = 0;
}

/* ---------------- 证据: /proc/self/fd + /proc/self/maps ---------------- */
static int fd_targets(const char* needle) {
    DIR* d = opendir("/proc/self/fd");
    struct dirent* e;
    int hit = 0;
    if (d == NULL) {
        return 0;
    }
    while ((e = readdir(d)) != NULL) {
        char path[64], link[512];
        ssize_t n;
        if (e->d_name[0] < '0' || e->d_name[0] > '9') {
            continue;
        }
        snprintf(path, sizeof(path), "/proc/self/fd/%s", e->d_name);
        n = readlink(path, link, sizeof(link) - 1);
        if (n <= 0) {
            continue;
        }
        link[n] = 0;
        if (strstr(link, needle) != NULL) {
            hit = 1;
            break;
        }
    }
    closedir(d);
    return hit;
}

static int maps_contains(const char* needle) {
    FILE* fp = fopen("/proc/self/maps", "r");
    char line[512];
    int hit = 0;
    if (fp == NULL) {
        return 0;
    }
    while (fgets(line, sizeof(line), fp) != NULL) {
        if (strstr(line, needle) != NULL) {
            hit = 1;
            break;
        }
    }
    fclose(fp);
    return hit;
}

/* ---------------- 对外接口 ---------------- */
extern "C" int hal_dvr_open(int x, int y, int w, int h, int fmt) {
    if (w <= 0 || h <= 0) {
        return -1;
    }
    teardown();
    s_rect_x = x;
    s_rect_y = y;
    s_rect_w = w;
    s_rect_h = h;
    s_fmt = fmt;
    memset(&s_stats, 0, sizeof(s_stats));
    s_open = 1;
    s_started = 0;
    s_visible = 1;   /* 每次 open 都从可见开始; 要藏由 UI 显式调 hal_dvr_set_visible(0) */
    return 0;
}

extern "C" void hal_dvr_close(void) {
    teardown();
    s_open = 0;
    s_started = 0;
}

extern "C" int hal_dvr_start(void) {
    if (!s_open) {
        return -1;
    }
    s_started = 1;   /* 真正的 surface/decoder 在首帧 submit 时创建(那时才知道分辨率) */
    return 0;
}

extern "C" int hal_dvr_stop(void) {
    teardown();
    s_started = 0;
    return 0;
}

/* 显示/隐藏预览图层(见 hal_dvr.h)。解码流水线照跑, 只是不往 overlay 刷。 */
extern "C" int hal_dvr_set_visible(int on) {
    s_visible = on ? 1 : 0;
    apply_visible();
    return 0;
}

extern "C" int hal_dvr_submit(const uint8_t* jpg, uint32_t len, uint64_t pts_us) {
    AVCodecBuffer* in;
    AVCodecBuffer* out;
    int guard;

    if (!s_open || !s_started || jpg == NULL || len == 0) {
        return -1;
    }
    s_stats.submitted++;

    /* 先校验 JPEG SOF；解析失败说明是半截或拼接帧，直接丢弃。 */
    {
        uint32_t jw = 0, jh = 0;

        if (!jpeg_sof_dims(jpg, len, &jw, &jh)) {
            s_stats.failed++;
            if ((s_stats.failed <= 3) || (s_stats.failed % 100) == 0) {
                printf("[dvr_hal] bad jpeg (no SOF), len=%u dropped (#%u failed)\n",
                       (unsigned)len, (unsigned)s_stats.failed);
            }
            return -1;
        }
        (void)jw;
        (void)jh;
    }

    if (ensure_decoder(jpg, len) != 0) {
        s_stats.failed++;
        return -1;
    }

    /* 先把上一帧解出的输出排空(最多 1 帧延迟) */
    while ((out = s_dec->dequeueOutputBuffer(0)) != NULL) {
        uint32_t flags = out->flags();

        /* 空输出不推给 vsink，避免清空 overlay；仅在 size > 0 时 render。 */
        if (out->size() > 0) {
            s_stats.displayed++;
            s_dec->releaseOutputBuffer(out, true);   /* render=true: 交给 vsink 上屏 */
        } else {
            /* render=false: 不把空帧推给 vsink, 也不该让 overlay 因此变空
             * (推了库内部只会报 "invalid buffer size")。 */
            s_dec->releaseOutputBuffer(out, false);
        }
        if (flags & BUFFER_FLAG_EOS) {
            break;
        }
    }

    in = s_dec->dequeueInputBuffer(200);
    if (in == NULL) {
        s_stats.dropped++;
        return -1;
    }
    if (len > in->capacity()) {
        s_stats.dropped++;
        printf("[dvr_hal] jpeg %u > input buffer %u, dropped\n",
               (unsigned)len, (unsigned)in->capacity());
        return -1;
    }
    memcpy(in->base(), jpg, len);
    in->setRange(0, len);
    in->setBufferInfo(0, 0, (int64_t)pts_us, 0);
    if (s_dec->queueInputBuffer(in) != 0) {
        s_stats.failed++;
        return -1;
    }

    /* 立刻再排空一次, 让刚入队的一帧尽快上屏 */
    for (guard = 0; guard < 4; guard++) {
        out = s_dec->dequeueOutputBuffer(0);
        if (out == NULL) {
            break;
        }
        /* 第二次排空同样只渲染非空输出。 */
        if (out->size() > 0) {
            s_stats.displayed++;
            s_dec->releaseOutputBuffer(out, true);
        } else {
            s_dec->releaseOutputBuffer(out, false);
        }
        if (out->flags() & BUFFER_FLAG_EOS) {
            break;
        }
    }

    /* 隐藏期间每帧重申一次可见性: vsink 收到新帧后有可能自己把图层又打开, 只 hide 一次不保险。
     * 可见时不做任何事(免得每帧多一次 ioctl)。 */
    if (!s_visible) {
        apply_visible();
    }
    return 0;
}

extern "C" int hal_dvr_get_rgba(uint8_t* dst, uint32_t stride, uint32_t w, uint32_t h) {
    (void)dst; (void)stride; (void)w; (void)h;
    return -1;   /* 硬解像素已直铺 overlay, UI 不搬运 */
}

extern "C" uint32_t hal_dvr_frame_seq(void) {
    return s_stats.displayed;
}

extern "C" int hal_dvr_backend(void) {
    return s_open ? HAL_DVR_BACKEND_HW : HAL_DVR_BACKEND_NONE;
}

extern "C" void hal_dvr_evidence(int* jdec_open, int* sw_jpeg_present) {
    if (jdec_open != NULL) {
        *jdec_open = fd_targets("/dev/jdec") || fd_targets("/dev/vdec");
    }
    if (sw_jpeg_present != NULL) {
        *sw_jpeg_present = maps_contains("libjpeg") || maps_contains("jpeg_start_decompress") ||
                           maps_contains("jinit_read") || maps_contains("libimage");
    }
}

extern "C" void hal_dvr_get_stats(hal_dvr_stats_t* out) {
    if (out != NULL) {
        *out = s_stats;
    }
}

#endif /* HAL_DVR_HW */
