#include <stdlib.h>
#include <string.h>

#include "atcsurface.h"
#include "fake_vendor.h"

static FakeSurfaceStats g_ss;

typedef struct {
    IAtcSurface base;
    int w, h, fmt;
    int count;
    int stride;
    unsigned char *mem;
} FakeSurface;

static int32_t f_addref(IAtcSurface *s) { (void)s; return 1; }
static void f_release(IAtcSurface *s)
{
    FakeSurface *f = (FakeSurface *)s;
    g_ss.released++;
    free(f->mem);
    free(f);
}
static int32_t f_request(IAtcSurface *s) { (void)s; return 0; }
static int32_t f_dequeue(IAtcSurface *s, atc_buffer_t *b)
{
    FakeSurface *f = (FakeSurface *)s;
    memset(b, 0, sizeof(*b));
    b->width = f->w;
    b->height = f->h;
    b->stride = f->stride;
    b->format = (u_int32_t)f->fmt;
    b->bits = f->mem;
    return 0;
}
static int32_t f_queue(IAtcSurface *s, atc_buffer_t *b)
{
    (void)s;
    (void)b;
    g_ss.queued++;
    return 0;
}
static int32_t f_reset(IAtcSurface *s) { (void)s; return 0; }
static int32_t f_fmt(IAtcSurface *s, int32_t fmt, u_int32_t fourcc)
{
    FakeSurface *f = (FakeSurface *)s;
    (void)fourcc;
    f->fmt = fmt;
    g_ss.buf_fmt = fmt;
    return 0;
}
static int32_t f_size(IAtcSurface *s, int32_t w, int32_t h)
{
    FakeSurface *f = (FakeSurface *)s;
    free(f->mem);
    f->w = w;
    f->h = h;
    f->stride = w * 4;
    f->mem = calloc(1, (size_t)f->stride * (size_t)h * 2);
    g_ss.buf_w = w;
    g_ss.buf_h = h;
    return 0;
}
static int32_t f_count(IAtcSurface *s, u_int32_t c) { ((FakeSurface *)s)->count = (int)c; return 0; }
static int32_t f_show(IAtcSurface *s) { (void)s; g_ss.shown = 1; g_ss.show_calls++; return 0; }
static int32_t f_hide(IAtcSurface *s) { (void)s; g_ss.shown = 0; g_ss.hide_calls++; return 0; }
static int32_t f_crop(IAtcSurface *s, int32_t x, int32_t y, int32_t w, int32_t h) { (void)s; (void)x; (void)y; (void)w; (void)h; return 0; }
static int32_t f_pos(IAtcSurface *s, int32_t x, int32_t y) { (void)s; g_ss.x = x; g_ss.y = y; return 0; }
static int32_t f_window(IAtcSurface *s, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)s;
    g_ss.x = x;
    g_ss.y = y;
    g_ss.w = w;
    g_ss.h = h;
    return 0;
}
static int32_t f_cap(IAtcSurface *s, u_int32_t c) { (void)s; (void)c; return 0; }
static int32_t f_key(IAtcSurface *s, u_int32_t c) { (void)s; (void)c; return 0; }
static int32_t f_z(IAtcSurface *s, u_int32_t o) { (void)s; g_ss.zorder = (int)o; return 0; }
static int32_t f_blank(IAtcSurface *s) { (void)s; return 0; }

static const IAtcSurfaceVtbl g_vtbl = {
    f_addref, f_release, f_request, f_dequeue, f_queue, f_reset, f_fmt, f_size, f_count,
    f_show, f_hide, f_crop, f_pos, f_window, f_cap, f_key, f_z, f_blank,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

IAtcSurface *atc_createsurface(ATC_SURFACE_TYPE_T type, int32_t w, int32_t h, int32_t format)
{
    FakeSurface *f;
    (void)type;
    if (g_ss.fail_create) return NULL;
    f = calloc(1, sizeof(*f));
    f->base.vtbl = &g_vtbl;
    f->w = w;
    f->h = h;
    f->fmt = format;
    f->stride = w * 4;
    f->mem = calloc(1, (size_t)f->stride * (size_t)h * 2);
    g_ss.created++;
    g_ss.last_fmt = format;
    g_ss.last_w = w;
    g_ss.last_h = h;
    return &f->base;
}

FakeSurfaceStats *fake_surface_stats(void) { return &g_ss; }

void fake_surface_reset(void) { memset(&g_ss, 0, sizeof(g_ss)); }
