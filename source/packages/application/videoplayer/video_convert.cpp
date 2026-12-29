#include "video_convert.h"

#include <string.h>

namespace {

struct Tables {
    int ytab[256];
    int rv[256];
    int gu[256];
    int gv[256];
    int bu[256];
    uint8_t clip[1024];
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
    for (int i = 0; i < 1024; i++) {
        int v = i - 256;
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

YuvConverter::YuvConverter() : cached_src_w_(0), cached_dst_w_(0) {}

bool YuvConverter::convert(const uint8_t *y, int ystride, const uint8_t *u, int ustride,
                           const uint8_t *v, int vstride, int src_w, int src_h, bool full_range,
                           bool bt709, uint8_t *dst, int dst_stride, int dst_w, int dst_h,
                           int out_format)
{
    if (!y || !u || !v || !dst || src_w < 2 || src_h < 2 || dst_w < 1 || dst_h < 1) return false;
    if (out_format != VCONV_RGB565 && out_format != VCONV_BGRA) return false;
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
                int r = t.clip[((yy + t.rv[vv]) >> 8) + 256];
                int g = t.clip[((yy + t.gu[uu] + t.gv[vv]) >> 8) + 256];
                int b = t.clip[((yy + t.bu[uu]) >> 8) + 256];
                d[dx] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
            }
        } else {
            uint32_t *d = (uint32_t *)(dst + (size_t)dy * (size_t)dst_stride);
            for (int dx = 0; dx < dst_w; dx++) {
                int sx = xs[dx];
                int yy = t.ytab[yr[sx]];
                int uu = ur[sx >> 1];
                int vv = vr[sx >> 1];
                uint32_t r = t.clip[((yy + t.rv[vv]) >> 8) + 256];
                uint32_t g = t.clip[((yy + t.gu[uu] + t.gv[vv]) >> 8) + 256];
                uint32_t b = t.clip[((yy + t.bu[uu]) >> 8) + 256];
                d[dx] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
    return true;
}
