/*
 * hal_dvr_sw.c --- DVR 视频显示 HAL: 软件 JPEG 解码(libjpeg)
 *
 * 与 hal_dvr_linux.cpp 同符号、二选一编译(hal_dvr.h 的 HAL_DVR_HW):
 *   HAL_DVR_HW=1 -> .cpp(硬解) 提供符号, 本文件为空 TU;
 *   HAL_DVR_HW=0 -> 本文件提供符号, .cpp 为空 TU(且不需要 directrender 头)。
 * 用途: HAL_DVR_HW=0 的产品或平台。
 *
 * 这条路径把 JPEG 解成 RGBA8888/RGB888 后台缓冲, UI 用 dvr_get_preview_rgba() 取像素,
 * 与硬解路径(直铺 overlay, UI 不搬运)语义不同, 靠 hal_dvr_get_rgba() 区分:
 * 硬解固定返回 -1。
 *
 * 纯 C, 编进 lib_mw.a; 只有这个文件依赖 libjpeg。
 */
#include "hal_dvr.h"

#if !HAL_DVR_HW

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <setjmp.h>
#include <jpeglib.h>

static int  s_open = 0;
static int  s_started = 0;
static int  s_rect_x = 0, s_rect_y = 0, s_rect_w = 0, s_rect_h = 0;
static int  s_fmt = HAL_DVR_FMT_RGBA8888;
static int  s_bpp = 4;

static uint8_t* s_buf[2] = {NULL, NULL};
static volatile int s_show = 0;

static volatile uint32_t s_seq = 0;
static hal_dvr_stats_t s_stats;

/* ---------------- libjpeg 错误处理: longjmp 到解码入口, 不 abort ---------------- */
static void jpeg_err_exit(j_common_ptr ci) {
    longjmp(*(jmp_buf*)ci->client_data, 1);
}

/* 静默 "Corrupt JPEG data..." 之类的警告刷屏(整帧会被丢弃, 不必打) */
static void jpeg_output_silent(j_common_ptr ci) {
    (void)ci;
}

/* 源 RGB(sw*sh*3) -> dst(w*h, s_fmt/s_bpp), 最近邻缩放 */
static void rgb_to_dst(const uint8_t* src, uint32_t sw, uint32_t sh,
                       uint8_t* dst, uint32_t dw, uint32_t dh, int fmt) {
    uint32_t y, x;
    for (y = 0; y < dh; y++) {
        uint32_t sy = (sh > 0 && dh > 0) ? (y * sh) / dh : 0;
        const uint8_t* line;
        uint8_t* dline;
        if (sy >= sh) {
            sy = sh - 1;
        }
        line = src + (size_t)sy * sw * 3;
        dline = dst + (size_t)y * dw * (uint32_t)(fmt == HAL_DVR_FMT_RGB888 ? 3 : 4);
        for (x = 0; x < dw; x++) {
            uint32_t sx = (sw > 0 && dw > 0) ? (x * sw) / dw : 0;
            const uint8_t* p;
            if (sx >= sw) {
                sx = sw - 1;
            }
            p = line + (size_t)sx * 3;
            if (fmt == HAL_DVR_FMT_RGB888) {
                uint8_t* d = dline + (size_t)x * 3;
                d[0] = p[0];
                d[1] = p[1];
                d[2] = p[2];
            } else {
                uint32_t* d = (uint32_t*)(dline + (size_t)x * 4);
                *d = 0xFF000000u | ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[0];
            }
        }
    }
}

/* 解码一帧到后台缓冲, 成功后切 s_show。0=成功。 */
static int decode_to_back(const uint8_t* jpg, uint32_t len) {
    struct jpeg_decompress_struct ci;
    struct jpeg_error_mgr je;
    jmp_buf jb;
    uint8_t* rgb = NULL;
    uint32_t w, h, got = 0;
    JSAMPARRAY row = NULL;
    int back, ok = -1;

    if (len == 0 || jpg == NULL || s_buf[0] == NULL) {
        return -1;
    }
    memset(&ci, 0, sizeof(ci));
    memset(&je, 0, sizeof(je));
    ci.err = jpeg_std_error(&je);
    je.error_exit = jpeg_err_exit;
    je.output_message = jpeg_output_silent;
    ci.client_data = &jb;
    if (setjmp(jb) != 0) {
        if (rgb != NULL) {
            free(rgb);
        }
        jpeg_destroy_decompress(&ci);
        return -1;
    }

    jpeg_create_decompress(&ci);
    jpeg_mem_src(&ci, jpg, (unsigned long)len);
    if (jpeg_read_header(&ci, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&ci);
        return -1;
    }
    ci.out_color_space = JCS_RGB;
    ci.dct_method = JDCT_FASTEST;
    ci.do_fancy_upsampling = FALSE;
    ci.do_block_smoothing = FALSE;
    ci.scale_num = 1;
    ci.scale_denom = 2;   /* 1/2 降采样，降低解码延迟 */
    jpeg_start_decompress(&ci);
    w = ci.output_width;
    h = ci.output_height;
    rgb = (uint8_t*)malloc((size_t)w * h * 3);
    if (rgb == NULL) {
        jpeg_destroy_decompress(&ci);
        return -1;
    }
    row = (*ci.mem->alloc_sarray)((j_common_ptr)&ci, JPOOL_IMAGE, w * 3, 1);
    while (ci.output_scanline < h) {
        JDIMENSION before = ci.output_scanline;
        jpeg_read_scanlines(&ci, row, 1);
        if (ci.output_scanline == before) {
            break;   /* 数据断, 放弃本帧(不留半截花屏) */
        }
        memcpy(rgb + (size_t)before * w * 3, row[0], (size_t)w * 3);
        got = ci.output_scanline;
    }
    jpeg_finish_decompress(&ci);
    if (je.num_warnings > 0 || got < h) {
        free(rgb);
        jpeg_destroy_decompress(&ci);
        return -1;
    }
    jpeg_destroy_decompress(&ci);

    back = 1 - s_show;
    if (s_buf[back] != NULL) {
        rgb_to_dst(rgb, w, h, s_buf[back], (uint32_t)s_rect_w, (uint32_t)s_rect_h, s_fmt);
        s_show = back;
        s_seq++;
        ok = 0;
    }
    free(rgb);
    return ok;
}

/* ---------------- 对外接口 ---------------- */
int hal_dvr_open(int x, int y, int w, int h, int fmt) {
    size_t need;
    if (w <= 0 || h <= 0) {
        return -1;
    }
    if (s_buf[0] != NULL && s_rect_w == w && s_rect_h == h && s_fmt == fmt) {
        s_rect_x = x;
        s_rect_y = y;
        return 0;
    }
    hal_dvr_close();
    s_bpp = (fmt == HAL_DVR_FMT_RGB888) ? 3 : 4;
    need = (size_t)w * h * (size_t)s_bpp;
    s_buf[0] = (uint8_t*)malloc(need);
    s_buf[1] = (uint8_t*)malloc(need);
    if (s_buf[0] == NULL || s_buf[1] == NULL) {
        hal_dvr_close();
        return -2;
    }
    memset(s_buf[0], 0, need);
    memset(s_buf[1], 0, need);
    s_show = 0;
    s_rect_x = x;
    s_rect_y = y;
    s_rect_w = w;
    s_rect_h = h;
    s_fmt = fmt;
    memset(&s_stats, 0, sizeof(s_stats));
    s_open = 1;
    return 0;
}

void hal_dvr_close(void) {
    if (s_buf[0]) { free(s_buf[0]); s_buf[0] = NULL; }
    if (s_buf[1]) { free(s_buf[1]); s_buf[1] = NULL; }
    s_open = 0;
    s_started = 0;
}

int hal_dvr_start(void) {
    if (!s_open) {
        return -1;
    }
    s_started = 1;
    return 0;
}

int hal_dvr_stop(void) {
    s_started = 0;
    return 0;
}

int hal_dvr_set_visible(int on) {
    (void)on;   /* 软解: 像素是 UI 自己贴的, 不画就没了, 没有独立图层要藏 */
    return 0;
}

int hal_dvr_submit(const uint8_t* jpg, uint32_t len, uint64_t pts_us) {
    int r;
    (void)pts_us;
    if (!s_open || !s_started || jpg == NULL || len == 0) {
        return -1;
    }
    s_stats.submitted++;
    r = decode_to_back(jpg, len);
    if (r == 0) {
        s_stats.displayed++;
    } else {
        s_stats.failed++;
    }
    return r;
}

int hal_dvr_get_rgba(uint8_t* dst, uint32_t stride, uint32_t w, uint32_t h) {
    uint32_t y;
    const uint8_t* src;
    if (dst == NULL || s_buf[s_show] == NULL || !s_open) {
        return -1;
    }
    if ((int)w > s_rect_w) {
        w = (uint32_t)s_rect_w;
    }
    if ((int)h > s_rect_h) {
        h = (uint32_t)s_rect_h;
    }
    src = s_buf[s_show];
    for (y = 0; y < h; y++) {
        memcpy(dst + (size_t)y * stride, src + (size_t)y * (uint32_t)s_rect_w * (uint32_t)s_bpp,
               (size_t)w * (uint32_t)s_bpp);
    }
    return 0;
}

uint32_t hal_dvr_frame_seq(void) {
    return s_seq;
}

int hal_dvr_backend(void) {
    return s_open ? HAL_DVR_BACKEND_SW : HAL_DVR_BACKEND_NONE;
}

void hal_dvr_evidence(int* jdec_open, int* sw_jpeg_present) {
    if (jdec_open != NULL) {
        *jdec_open = 0;          /* 本后端不碰 /dev/jdec */
    }
    if (sw_jpeg_present != NULL) {
        *sw_jpeg_present = 1;    /* 本文件就是 libjpeg 软解 */
    }
}

void hal_dvr_get_stats(hal_dvr_stats_t* out) {
    if (out != NULL) {
        *out = s_stats;
    }
}

#endif /* !HAL_DVR_HW */
