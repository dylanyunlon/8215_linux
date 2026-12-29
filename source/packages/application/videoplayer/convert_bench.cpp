#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vector>

#include "video_convert.h"

namespace {

double now_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

struct Case {
    int sw, sh, dw, dh;
    const char *name;
};

void run(const Case &c, int fmt, int iterations)
{
    std::vector<uint8_t> yp((size_t)c.sw * c.sh), up((size_t)c.sw * c.sh / 4 + c.sw), vp(up.size());
    unsigned seed = 7;
    for (auto &b : yp) { seed = seed * 1103515245u + 12345u; b = (uint8_t)(seed >> 16); }
    for (auto &b : up) { seed = seed * 1103515245u + 12345u; b = (uint8_t)(seed >> 16); }
    for (auto &b : vp) { seed = seed * 1103515245u + 12345u; b = (uint8_t)(seed >> 16); }
    int bpp = fmt == VCONV_RGB565 ? 2 : 4;
    std::vector<uint8_t> a((size_t)c.dw * c.dh * bpp), b(a.size());
    YuvConverter fast, slow;
    slow.set_force_scalar(true);
    double t0 = now_ms();
    for (int i = 0; i < iterations; i++)
        fast.convert(yp.data(), c.sw, up.data(), c.sw / 2, vp.data(), c.sw / 2, c.sw, c.sh, false, true,
                     a.data(), c.dw * bpp, c.dw, c.dh, fmt);
    double t1 = now_ms();
    for (int i = 0; i < iterations; i++)
        slow.convert(yp.data(), c.sw, up.data(), c.sw / 2, vp.data(), c.sw / 2, c.sw, c.sh, false, true,
                     b.data(), c.dw * bpp, c.dw, c.dh, fmt);
    double t2 = now_ms();
    int worst = 0;
    size_t px = (size_t)c.dw * c.dh;
    for (size_t i = 0; i < px; i++) {
        int d;
        if (fmt == VCONV_RGB565) {
            uint16_t p = ((uint16_t *)a.data())[i], q = ((uint16_t *)b.data())[i];
            int dr = abs(((p >> 11) & 31) - ((q >> 11) & 31));
            int dg = abs(((p >> 5) & 63) - ((q >> 5) & 63));
            int db = abs((p & 31) - (q & 31));
            d = dr > dg ? dr : dg;
            d = d > db ? d : db;
        } else {
            uint32_t p = ((uint32_t *)a.data())[i], q = ((uint32_t *)b.data())[i];
            int dr = abs((int)((p >> 16) & 255) - (int)((q >> 16) & 255));
            int dg = abs((int)((p >> 8) & 255) - (int)((q >> 8) & 255));
            int db = abs((int)(p & 255) - (int)(q & 255));
            d = dr > dg ? dr : dg;
            d = d > db ? d : db;
        }
        if (d > worst) worst = d;
    }
    printf("%-18s %s  fast=%.2f ms  scalar=%.2f ms  speedup=%.1fx  worst_diff=%d\n", c.name,
           fmt == VCONV_RGB565 ? "rgb565" : "bgra  ", (t1 - t0) / iterations, (t2 - t1) / iterations,
           (t2 - t1) / (t1 - t0 > 0 ? t1 - t0 : 1), worst);
}

}

int main(int argc, char **argv)
{
    int iterations = argc > 1 ? atoi(argv[1]) : 20;
    const Case cases[] = {{640, 360, 640, 360, "360p same size"},
                          {854, 480, 854, 480, "480p same size"},
                          {1280, 720, 1024, 576, "720p to 1024x576"},
                          {1920, 1080, 1024, 576, "1080p to 1024x576"}};
    printf("neon=%d iterations=%d\n", YuvConverter::has_neon() ? 1 : 0, iterations);
    for (const Case &c : cases) run(c, VCONV_RGB565, iterations);
    for (const Case &c : cases) run(c, VCONV_BGRA, iterations);
    return 0;
}
