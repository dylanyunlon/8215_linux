#define __STDC_CONSTANT_MACROS
#include <math.h>
#include <stdio.h>
#include <vector>

extern "C" {
#include <libavutil/imgutils.h>
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>
}

#include "check.h"
#include "video_convert.h"

namespace {

void unpack565(uint16_t p, int *r, int *g, int *b)
{
    *r = ((p >> 11) & 31) * 255 / 31;
    *g = ((p >> 5) & 63) * 255 / 63;
    *b = (p & 31) * 255 / 31;
}

bool near_rgb(uint16_t p, int r, int g, int b, int tol)
{
    int pr, pg, pb;
    unpack565(p, &pr, &pg, &pb);
    return abs(pr - r) <= tol && abs(pg - g) <= tol && abs(pb - b) <= tol;
}

uint16_t solid(int yv, int uv, int vv, bool full, bool bt709)
{
    uint8_t y[4] = {(uint8_t)yv, (uint8_t)yv, (uint8_t)yv, (uint8_t)yv};
    uint8_t u[1] = {(uint8_t)uv};
    uint8_t v[1] = {(uint8_t)vv};
    uint16_t out[4];
    YuvConverter c;
    CHECK(c.convert(y, 2, u, 1, v, 1, 2, 2, full, bt709, (uint8_t *)out, 4, 2, 2, VCONV_RGB565));
    return out[0];
}

void test_colors()
{
    CHECK(near_rgb(solid(235, 128, 128, false, false), 255, 255, 255, 8));
    CHECK(near_rgb(solid(16, 128, 128, false, false), 0, 0, 0, 8));
    CHECK(near_rgb(solid(81, 90, 240, false, false), 255, 0, 0, 12));
    CHECK(near_rgb(solid(145, 54, 34, false, false), 0, 255, 0, 12));
    CHECK(near_rgb(solid(41, 240, 110, false, false), 0, 0, 255, 12));
    CHECK(near_rgb(solid(128, 128, 128, false, false), 130, 130, 130, 8));
    CHECK(near_rgb(solid(128, 128, 128, true, false), 128, 128, 128, 8));
    CHECK(near_rgb(solid(63, 102, 240, false, true), 255, 0, 0, 14));
    CHECK(near_rgb(solid(173, 42, 26, false, true), 0, 255, 0, 14));
    CHECK(near_rgb(solid(32, 240, 118, false, true), 0, 0, 255, 14));
}

void test_bgra_and_scaling()
{
    uint8_t y[16];
    uint8_t u[4] = {128, 128, 128, 128};
    uint8_t v[4] = {128, 128, 128, 128};
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) y[r * 4 + c] = c < 2 ? 235 : 16;
    uint32_t out[64];
    YuvConverter conv;
    CHECK(conv.convert(y, 4, u, 2, v, 2, 4, 4, false, false, (uint8_t *)out, 32, 8, 8, VCONV_BGRA));
    for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 8; c++) {
            uint32_t px = out[r * 8 + c];
            CHECK_EQ(px >> 24, 255);
            if (c < 4) CHECK((px & 0xFF) > 245);
            else CHECK((px & 0xFF) < 10);
        }
    }
    uint32_t small[4];
    CHECK(conv.convert(y, 4, u, 2, v, 2, 4, 4, false, false, (uint8_t *)small, 8, 2, 2, VCONV_BGRA));
    CHECK((small[0] & 0xFF) > 245);
    CHECK((small[1] & 0xFF) < 10);
    CHECK(!conv.convert(y, 4, u, 2, v, 2, 4, 4, false, false, (uint8_t *)small, 8, 2, 2, 99));
    CHECK(!conv.convert(nullptr, 4, u, 2, v, 2, 4, 4, false, false, (uint8_t *)small, 8, 2, 2, VCONV_BGRA));
}

double mean_diff(bool bt709, bool full)
{
    const int w = 96;
    const int h = 64;
    std::vector<uint8_t> yp((size_t)w * h), up((size_t)w * h / 4), vp((size_t)w * h / 4);
    for (int r = 0; r < h; r++)
        for (int c = 0; c < w; c++) yp[(size_t)r * w + c] = (uint8_t)(24 + (c * 200 / w) + (r * 20 / h));
    for (int r = 0; r < h / 2; r++)
        for (int c = 0; c < w / 2; c++) {
            up[(size_t)r * (w / 2) + c] = (uint8_t)(60 + c * 130 / (w / 2));
            vp[(size_t)r * (w / 2) + c] = (uint8_t)(200 - r * 120 / (h / 2));
        }
    std::vector<uint16_t> ours((size_t)w * h), ref((size_t)w * h);
    YuvConverter conv;
    conv.convert(yp.data(), w, up.data(), w / 2, vp.data(), w / 2, w, h, full, bt709,
                 (uint8_t *)ours.data(), w * 2, w, h, VCONV_RGB565);
    SwsContext *sws = sws_getContext(w, h, full ? AV_PIX_FMT_YUVJ420P : AV_PIX_FMT_YUV420P, w, h,
                                     AV_PIX_FMT_RGB565LE, SWS_POINT, nullptr, nullptr, nullptr);
    if (bt709 || full) {
        const int *inv = sws_getCoefficients(bt709 ? SWS_CS_ITU709 : SWS_CS_ITU601);
        const int *tbl = sws_getCoefficients(SWS_CS_DEFAULT);
        sws_setColorspaceDetails(sws, inv, full ? 1 : 0, tbl, 0, 0, 1 << 16, 1 << 16);
    }
    const uint8_t *src[4] = {yp.data(), up.data(), vp.data(), nullptr};
    int ls[4] = {w, w / 2, w / 2, 0};
    uint8_t *dst[4] = {(uint8_t *)ref.data(), nullptr, nullptr, nullptr};
    int dl[4] = {w * 2, 0, 0, 0};
    sws_scale(sws, src, ls, 0, h, dst, dl);
    sws_freeContext(sws);
    double total = 0;
    for (size_t i = 0; i < ours.size(); i++) {
        int r1, g1, b1, r2, g2, b2;
        unpack565(ours[i], &r1, &g1, &b1);
        unpack565(ref[i], &r2, &g2, &b2);
        total += abs(r1 - r2) + abs(g1 - g2) + abs(b1 - b2);
    }
    return total / (double)(ours.size() * 3);
}

void test_matches_swscale()
{
    CHECK(mean_diff(false, false) < 6.0);
    CHECK(mean_diff(true, false) < 6.0);
    CHECK(mean_diff(false, true) < 6.0);
}

void test_extreme_values_clamp()
{
    const int ys[] = {0, 1, 15, 16, 17, 128, 235, 240, 254, 255};
    const int cs[] = {0, 1, 5, 127, 128, 129, 250, 254, 255};
    for (int force = 0; force < 2; force++) {
        for (int mode = 0; mode < 4; mode++) {
            bool full = mode & 1;
            bool bt709 = mode & 2;
            double kr = bt709 ? 1.5748 : 1.402;
            double kgu = bt709 ? 0.1873 : 0.34414;
            double kgv = bt709 ? 0.4681 : 0.71414;
            double kb = bt709 ? 1.8556 : 1.772;
            for (int yv : ys) {
                for (int uv : cs) {
                    for (int vv : cs) {
                        uint8_t y[32], u[16], v[16];
                        for (int i = 0; i < 32; i++) y[i] = (uint8_t)yv;
                        for (int i = 0; i < 16; i++) { u[i] = (uint8_t)uv; v[i] = (uint8_t)vv; }
                        uint32_t out[16];
                        YuvConverter conv;
                        conv.set_force_scalar(force == 1);
                        CHECK(conv.convert(y, 16, u, 8, v, 8, 16, 2, full, bt709, (uint8_t *)out, 64, 16, 1, VCONV_BGRA));
                        double yy = full ? yv : (yv - 16) * 1.16438;
                        double sc = full ? 1.0 : 1.13839;
                        double rr = yy + sc * kr * (vv - 128);
                        double gg = yy - sc * kgu * (uv - 128) - sc * kgv * (vv - 128);
                        double bb = yy + sc * kb * (uv - 128);
                        auto cl = [](double x) { return x < 0 ? 0.0 : (x > 255 ? 255.0 : x); };
                        int er = (int)(cl(rr) + 0.5), eg = (int)(cl(gg) + 0.5), eb = (int)(cl(bb) + 0.5);
                        int ar = (out[0] >> 16) & 255, ag = (out[0] >> 8) & 255, ab = out[0] & 255;
                        if (abs(ar - er) > 4 || abs(ag - eg) > 4 || abs(ab - eb) > 4)
                            fprintf(stderr, "clamp: force=%d full=%d bt709=%d y=%d u=%d v=%d got %d,%d,%d want %d,%d,%d\n",
                                    force, full, bt709, yv, uv, vv, ar, ag, ab, er, eg, eb);
                        CHECK(abs(ar - er) <= 4);
                        CHECK(abs(ag - eg) <= 4);
                        CHECK(abs(ab - eb) <= 4);
                    }
                }
            }
        }
    }
}

void test_neon_matches_scalar()
{
    if (!YuvConverter::has_neon()) return;
    struct Case { int sw, sh, dw, dh; };
    const Case cases[] = {{640, 360, 640, 360}, {1280, 720, 1024, 576}, {854, 480, 854, 480},
                          {100, 60, 100, 60},   {98, 50, 130, 70},      {640, 360, 320, 180},
                          {34, 20, 17, 10},     {16, 4, 16, 4},         {18, 6, 18, 6}};
    unsigned seed = 12345;
    auto rnd = [&seed]() { seed = seed * 1103515245u + 12345u; return (uint8_t)(seed >> 16); };
    for (const Case &c : cases) {
        std::vector<uint8_t> yp((size_t)c.sw * c.sh), up((size_t)c.sw * c.sh / 4 + c.sw), vp(up.size());
        for (auto &b : yp) b = rnd();
        for (auto &b : up) b = rnd();
        for (auto &b : vp) b = rnd();
        for (int fmt = 0; fmt < 2; fmt++) {
            for (int mode = 0; mode < 4; mode++) {
                bool full = mode & 1;
                bool bt709 = mode & 2;
                int format = fmt == 0 ? VCONV_RGB565 : VCONV_BGRA;
                int bpp = fmt == 0 ? 2 : 4;
                std::vector<uint8_t> a((size_t)c.dw * c.dh * bpp), b(a.size());
                YuvConverter fast, slow;
                slow.set_force_scalar(true);
                CHECK(fast.convert(yp.data(), c.sw, up.data(), c.sw / 2, vp.data(), c.sw / 2, c.sw, c.sh,
                                   full, bt709, a.data(), c.dw * bpp, c.dw, c.dh, format));
                CHECK(slow.convert(yp.data(), c.sw, up.data(), c.sw / 2, vp.data(), c.sw / 2, c.sw, c.sh,
                                   full, bt709, b.data(), c.dw * bpp, c.dw, c.dh, format));
                int worst = 0;
                size_t big = 0;
                size_t px = (size_t)c.dw * c.dh;
                for (size_t i = 0; i < px; i++) {
                    int d;
                    if (fmt == 0) {
                        uint16_t p = ((uint16_t *)a.data())[i], q = ((uint16_t *)b.data())[i];
                        int dr = abs(((p >> 11) & 31) - ((q >> 11) & 31));
                        int dg = abs(((p >> 5) & 63) - ((q >> 5) & 63));
                        int db = abs((p & 31) - (q & 31));
                        d = dr > dg ? dr : dg;
                        d = d > db ? d : db;
                        if (d > 1) big++;
                    } else {
                        uint32_t p = ((uint32_t *)a.data())[i], q = ((uint32_t *)b.data())[i];
                        int dr = abs((int)((p >> 16) & 255) - (int)((q >> 16) & 255));
                        int dg = abs((int)((p >> 8) & 255) - (int)((q >> 8) & 255));
                        int db = abs((int)(p & 255) - (int)(q & 255));
                        d = dr > dg ? dr : dg;
                        d = d > db ? d : db;
                        if (d > 3) big++;
                        CHECK_EQ(p >> 24, 255);
                    }
                    if (d > worst) worst = d;
                }
                if (worst > (fmt == 0 ? 2 : 5) || big * 100 > px)
                    fprintf(stderr, "neon diff: %dx%d->%dx%d fmt=%d full=%d bt709=%d worst=%d big=%zu of %zu\n", c.sw, c.sh, c.dw, c.dh, fmt, full, bt709, worst, big, px);
                CHECK(worst <= (fmt == 0 ? 2 : 5));
                CHECK(big * 100 <= px);
            }
        }
    }
}

}

int main()
{
    test_colors();
    test_bgra_and_scaling();
    test_extreme_values_clamp();
    test_matches_swscale();
    test_neon_matches_scalar();
    REPORT();
}
