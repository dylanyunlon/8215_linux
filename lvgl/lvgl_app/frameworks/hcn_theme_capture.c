/**
 * @file hcn_theme_capture.c
 * @brief Visible-frame capture used by the theme dissolve transition.
 */

#include "hcn_theme_capture.h"

#include <string.h>

static hcn_theme_capture_cb_t s_backend;

static bool capture_format_supported(lv_color_format_t format)
{
    return format == LV_COLOR_FORMAT_ARGB8888 || format == LV_COLOR_FORMAT_XRGB8888 ||
           format == LV_COLOR_FORMAT_ARGB8888_PREMULTIPLIED;
}

static void capture_force_opaque(lv_draw_buf_t *buf)
{
    uint32_t y;

    for (y = 0; y < buf->header.h; y++) {
        uint8_t *px = buf->data + y * buf->header.stride;
        int32_t x;

        for (x = 0; x < (int32_t)buf->header.w; x++) {
            px[x * 4 + 3] = 0xff;
        }
    }
}

static lv_draw_buf_t *capture_active_buffer(lv_display_t *display)
{
    lv_draw_buf_t *src = lv_display_get_buf_active(display);
    lv_draw_buf_t *dst;
    int32_t width = lv_display_get_horizontal_resolution(display);
    int32_t height = lv_display_get_vertical_resolution(display);
    uint32_t row_bytes;
    uint32_t y;

    if (src == NULL || src->data == NULL || width <= 0 || height <= 0) {
        return NULL;
    }

    /*
     * Partial render modes expose only a slice of the screen through the
     * active buffer; those backends must register a capture callback.
     */
    if (src->header.w != (uint32_t)width || src->header.h != (uint32_t)height) {
        return NULL;
    }
    if (!capture_format_supported(src->header.cf)) {
        return NULL;
    }

    dst = lv_draw_buf_create(width, height, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
    if (dst == NULL) {
        return NULL;
    }

    row_bytes = (uint32_t)width * 4u;
    for (y = 0; y < (uint32_t)height; y++) {
        memcpy(dst->data + y * dst->header.stride, src->data + y * src->header.stride, row_bytes);
    }
    capture_force_opaque(dst);
    return dst;
}

void hcn_theme_capture_set_backend(hcn_theme_capture_cb_t capture)
{
    s_backend = capture;
}

lv_draw_buf_t *hcn_theme_capture_frame(lv_display_t *display)
{
    if (display == NULL) {
        return NULL;
    }

    if (s_backend != NULL) {
        return s_backend(display);
    }

    return capture_active_buffer(display);
}
