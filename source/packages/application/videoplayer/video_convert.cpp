#include "video_convert.h"

#include <string.h>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define VCONV_HAVE_NEON 1
#elif defined(VCONV_TEST_NEON)
#include "NEON_2_SSE.h"
#define VCONV_HAVE_NEON 1
#endif

namespace {

struct Tables {
    int ytab[256];
    int rv[256];
    int gu[256];
    int gv[256];
    int bu[256];
    uint8_t clip[1280];
};

void build(Tables *t, bool full_range, bool bt709)
{
    int ky = full_range ? 256 : 298;
    int yoff = full_range ? 0 : 16;
    int crv, cgu, cgv, cbu;
    if (full_range) {
        if (bt709) { crv = 403; cgu = 48; cgv = 120; cbu = 475; }
        else { crv = 359; cgu = 88; cgv = 183; cbu = 454; }
    } else {
        if (bt709) { crv = 459; cgu = 55; cgv = 136; cbu = 541; }
        else { crv = 409; cgu = 100; cgv = 208; cbu = 516; }
    }
    for (int i = 0; i < 256; i++) {
        t->ytab[i] = ky * (i - yoff) + 128;
        t->rv[i] = crv * (i - 128);
        t->gu[i] = -cgu * (i - 128);
        t->gv[i] = -cgv * (i - 128);
        t->bu[i] = cbu * (i - 128);
    }
    for (int i = 0; i < 1280; i++) {
        int v = i - 512;
        t->clip[i] = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
    }
}

const Tables &tables(bool full_range, bool bt709)
{
    static const Tables t[4] = {
        [] { Tables x; build(&x, false, false); return x; }(),
        [] { Tables x; build(&x, false, true); return x; }(),
        [] { Tables x; build(&x, true, false); return x; }(),
        [] { Tables x; build(&x, true, true); return x; }()
    };
    return t[(full_range ? 2 : 0) + (bt709 ? 1 : 0)];
}

}

YuvConverter::YuvConverter() : cached_src_w_(0), cached_dst_w_(0), force_scalar_(false) {}

bool YuvConverter::has_neon()
{
#ifdef VCONV_HAVE_NEON
    return true;
#else
    return false;
#endif
}

bool YuvConverter::convert(const uint8_t *y, int ystride, const uint8_t *u, int ustride,
                           const uint8_t *v, int vstride, int src_w, int src_h, bool full_range,
                           bool bt709, uint8_t *dst, int dst_stride, int dst_w, int dst_h,
                           int out_format)
{
    if (!y || !u || !v || !dst || src_w < 2 || src_h < 2 || dst_w < 1 || dst_h < 1) return false;
    if (out_format != VCONV_RGB565 && out_format != VCONV_BGRA) return false;
#ifdef VCONV_HAVE_NEON
    if (!force_scalar_)
        return convert_neon(y, ystride, u, ustride, v, vstride, src_w, src_h, full_range, bt709, dst,
                            dst_stride, dst_w, dst_h, out_format);
#endif
    if (cached_src_w_ != src_w || cached_dst_w_ != dst_w) {
        xs_.resize((size_t)dst_w);
        for (int x = 0; x < dst_w; x++) xs_[(size_t)x] = (int)((long long)x * src_w / dst_w);
        cached_src_w_ = src_w;
        cached_dst_w_ = dst_w;
    }
    const Tables &t = tables(full_range, bt709);
    const int *xs = xs_.data();
    for (int dy = 0; dy < dst_h; dy++) {
        int sy = (int)((long long)dy * src_h / dst_h);
        const uint8_t *yr = y + (size_t)sy * (size_t)ystride;
        const uint8_t *ur = u + (size_t)(sy >> 1) * (size_t)ustride;
        const uint8_t *vr = v + (size_t)(sy >> 1) * (size_t)vstride;
        if (out_format == VCONV_RGB565) {
            uint16_t *d = (uint16_t *)(dst + (size_t)dy * (size_t)dst_stride);
            for (int dx = 0; dx < dst_w; dx++) {
                int sx = xs[dx];
                int yy = t.ytab[yr[sx]];
                int uu = ur[sx >> 1];
                int vv = vr[sx >> 1];
                int r = t.clip[((yy + t.rv[vv]) >> 8) + 512];
                int g = t.clip[((yy + t.gu[uu] + t.gv[vv]) >> 8) + 512];
                int b = t.clip[((yy + t.bu[uu]) >> 8) + 512];
                d[dx] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
            }
        } else {
            uint32_t *d = (uint32_t *)(dst + (size_t)dy * (size_t)dst_stride);
            for (int dx = 0; dx < dst_w; dx++) {
                int sx = xs[dx];
                int yy = t.ytab[yr[sx]];
                int uu = ur[sx >> 1];
                int vv = vr[sx >> 1];
                uint32_t r = t.clip[((yy + t.rv[vv]) >> 8) + 512];
                uint32_t g = t.clip[((yy + t.gu[uu] + t.gv[vv]) >> 8) + 512];
                uint32_t b = t.clip[((yy + t.bu[uu]) >> 8) + 512];
                d[dx] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
    return true;
}

#ifdef VCONV_HAVE_NEON

namespace {

struct Coef {
    int16_t ky;
    int16_t yoff;
    int16_t crv;
    int16_t cgu;
    int16_t cgv;
    int16_t cbu;
};

Coef coef(bool full_range, bool bt709)
{
    if (full_range) return bt709 ? Coef{64, 0, 101, 12, 30, 119} : Coef{64, 0, 90, 22, 46, 113};
    return bt709 ? Coef{74, 16, 115, 14, 34, 135} : Coef{74, 16, 102, 25, 52, 129};
}

inline void convert8(uint8x8_t y8, uint8x8_t u8, uint8x8_t v8, const Coef &k, uint8x8_t *r8, uint8x8_t *g8,
                     uint8x8_t *b8)
{
    int16x8_t y = vreinterpretq_s16_u16(vmovl_u8(y8));
    int16x8_t u = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(u8)), vdupq_n_s16(128));
    int16x8_t v = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(v8)), vdupq_n_s16(128));
    int16x8_t yy = vmlaq_n_s16(vdupq_n_s16(32), vsubq_s16(y, vdupq_n_s16(k.yoff)), k.ky);
    int16x8_t rc = vmulq_n_s16(v, k.crv);
    int16x8_t gc = vaddq_s16(vmulq_n_s16(u, (int16_t)-k.cgu), vmulq_n_s16(v, (int16_t)-k.cgv));
    int16x8_t bc = vmulq_n_s16(u, k.cbu);
    *r8 = vqmovun_s16(vshrq_n_s16(vqaddq_s16(yy, rc), 6));
    *g8 = vqmovun_s16(vshrq_n_s16(vqaddq_s16(yy, gc), 6));
    *b8 = vqmovun_s16(vshrq_n_s16(vqaddq_s16(yy, bc), 6));
}

inline uint16x8_t pack565(uint8x8_t r, uint8x8_t g, uint8x8_t b)
{
    uint16x8_t res = vshll_n_u8(r, 8);
    res = vsriq_n_u16(res, vshll_n_u8(g, 8), 5);
    return vsriq_n_u16(res, vshll_n_u8(b, 8), 11);
}

void row_neon(const uint8_t *yr, const uint8_t *ur, const uint8_t *vr, int w, const Coef &k, bool rgb565,
              uint8_t *out)
{
    int x = 0;
    for (; x + 16 <= w; x += 16) {
        uint8x16_t y16 = vld1q_u8(yr + x);
        uint8x8x2_t uu = vzip_u8(vld1_u8(ur + x / 2), vld1_u8(ur + x / 2));
        uint8x8x2_t vv = vzip_u8(vld1_u8(vr + x / 2), vld1_u8(vr + x / 2));
        for (int half = 0; half < 2; half++) {
            uint8x8_t r8, g8, b8;
            uint8x8_t y8 = half ? vget_high_u8(y16) : vget_low_u8(y16);
            convert8(y8, uu.val[half], vv.val[half], k, &r8, &g8, &b8);
            if (rgb565) {
                vst1q_u16((uint16_t *)(out + (size_t)(x + half * 8) * 2), pack565(r8, g8, b8));
            } else {
                uint8x8x4_t px;
                px.val[0] = b8;
                px.val[1] = g8;
                px.val[2] = r8;
                px.val[3] = vdup_n_u8(255);
                vst4_u8(out + (size_t)(x + half * 8) * 4, px);
            }
        }
    }
    for (; x < w; x++) {
        int yy = (yr[x] - k.yoff) * k.ky + 32;
        int uu = ur[x >> 1] - 128;
        int vv = vr[x >> 1] - 128;
        int r = (yy + vv * k.crv) >> 6;
        int g = (yy - uu * k.cgu - vv * k.cgv) >> 6;
        int b = (yy + uu * k.cbu) >> 6;
        r = r < 0 ? 0 : (r > 255 ? 255 : r);
        g = g < 0 ? 0 : (g > 255 ? 255 : g);
        b = b < 0 ? 0 : (b > 255 ? 255 : b);
        if (rgb565) ((uint16_t *)out)[x] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
        else ((uint32_t *)out)[x] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
}

}

bool YuvConverter::convert_neon(const uint8_t *y, int ystride, const uint8_t *u, int ustride,
                                const uint8_t *v, int vstride, int src_w, int src_h, bool full_range,
                                bool bt709, uint8_t *dst, int dst_stride, int dst_w, int dst_h,
                                int out_format)
{
    const Coef k = coef(full_range, bt709);
    const bool rgb565 = out_format == VCONV_RGB565;
    const int bpp = rgb565 ? 2 : 4;
    const bool direct = dst_w == src_w;
    if (!direct) {
        if (cached_src_w_ != src_w || cached_dst_w_ != dst_w) {
            xs_.resize((size_t)dst_w);
            for (int x = 0; x < dst_w; x++) xs_[(size_t)x] = (int)((long long)x * src_w / dst_w);
            cached_src_w_ = src_w;
            cached_dst_w_ = dst_w;
        }
        row_.resize((size_t)src_w * (size_t)bpp);
    }
    int last_sy = -1;
    for (int dy = 0; dy < dst_h; dy++) {
        int sy = (int)((long long)dy * src_h / dst_h);
        uint8_t *drow = dst + (size_t)dy * (size_t)dst_stride;
        const uint8_t *yr = y + (size_t)sy * (size_t)ystride;
        const uint8_t *ur = u + (size_t)(sy >> 1) * (size_t)ustride;
        const uint8_t *vr = v + (size_t)(sy >> 1) * (size_t)vstride;
        if (direct) {
            row_neon(yr, ur, vr, src_w, k, rgb565, drow);
            continue;
        }
        if (sy != last_sy) {
            row_neon(yr, ur, vr, src_w, k, rgb565, row_.data());
            last_sy = sy;
        }
        const int *xs = xs_.data();
        if (rgb565) {
            const uint16_t *s = (const uint16_t *)row_.data();
            uint16_t *d = (uint16_t *)drow;
            for (int dx = 0; dx < dst_w; dx++) d[dx] = s[xs[dx]];
        } else {
            const uint32_t *s = (const uint32_t *)row_.data();
            uint32_t *d = (uint32_t *)drow;
            for (int dx = 0; dx < dst_w; dx++) d[dx] = s[xs[dx]];
        }
    }
    return true;
}

#else

bool YuvConverter::convert_neon(const uint8_t *, int, const uint8_t *, int, const uint8_t *, int, int, int,
                                bool, bool, uint8_t *, int, int, int, int)
{
    return false;
}

#endif
