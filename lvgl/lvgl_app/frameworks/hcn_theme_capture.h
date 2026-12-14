/**
 * @file hcn_theme_capture.h
 * @brief Copies the frame currently on screen so one theme can dissolve into the next.
 */

#ifndef HCN_THEME_CAPTURE_H
#define HCN_THEME_CAPTURE_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Backends whose rendered pixels are not reachable through the active draw
 * buffer register a capture callback here. The callback returns a new
 * ARGB8888 draw buffer owned by the caller, or NULL on failure.
 */
typedef lv_draw_buf_t *(*hcn_theme_capture_cb_t)(lv_display_t *display);

void hcn_theme_capture_set_backend(hcn_theme_capture_cb_t capture);

/*
 * Returns a new ARGB8888 copy of the visible frame, or NULL when the backend
 * cannot expose it. The caller destroys the returned buffer.
 */
lv_draw_buf_t *hcn_theme_capture_frame(lv_display_t *display);

#ifdef __cplusplus
}
#endif

#endif /* HCN_THEME_CAPTURE_H */
