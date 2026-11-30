/**
 * @file lyrics_view.h
 * @brief vgcanvas custom-drawn scrolling lyrics — Mineradio style.
 *
 * Method 3: Uses EVT_PAINT + vgcanvas (NanoVG GLES2) for:
 *   - Multi-line lyrics with highlighted current line
 *   - Smooth vertical scroll between line changes (cubic ease-out)
 *   - Horizontal auto-scroll for long lines that exceed container width
 *   - Edge fade (gradient mask) at top/bottom boundaries
 *   - Per-line font size / opacity based on distance from center
 *
 * Rendering pipeline:
 *   timer_tick (16ms) → update offsets → widget_invalidate_force
 *   → EVT_PAINT → on_lyrics_paint() → vgcanvas_* calls
 *
 * Reference: Mineradio stage-lyrics + LyricsView.java (Android)
 *
 * Copyright (C) AutoChips Inc. All rights reserved.
 */

#ifndef LYRICS_VIEW_H
#define LYRICS_VIEW_H

#include "awtk.h"
#include "music_app.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LRC_VISIBLE_LINES  9
#define LRC_CENTER_IDX     4

typedef struct _lyrics_view_ctx {
    widget_t*         container;
    const lrc_data_t* lrc;
    int               cur_line;

    int     scroll_timer_id;
    float   vy;
    float   vy_start;
    float   vy_target;
    int     vy_elapsed;
    int     vy_duration;

    float   hx;
    int     hx_timer_id;
    int     hx_pause_ms;
    int     hx_paused;
    float   hx_max;
    int     hx_direction;

    int     line_height;
    int     container_w;
    int     container_h;
    int     fade_height;
    int     x_off, y_off;
} lyrics_view_ctx_t;

lyrics_view_ctx_t* lyrics_view_create(widget_t* parent,
                                       xy_t x, xy_t y, wh_t w, wh_t h);

void lyrics_view_set_data(lyrics_view_ctx_t* ctx, const lrc_data_t* lrc);

void lyrics_view_seek(lyrics_view_ctx_t* ctx, int time_ms);

void lyrics_view_reset(lyrics_view_ctx_t* ctx);

void lyrics_view_destroy(lyrics_view_ctx_t* ctx);

#ifdef __cplusplus
}
#endif

#endif
