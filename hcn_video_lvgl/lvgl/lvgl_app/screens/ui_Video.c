#include "ui_Video.h"

#include <errno.h>
#include <stddef.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "media_video.h"
#include "ui_Video_style.h"

#define LIST_CHUNK 40
#define LIST_ROW_H 72
#define BAR_HIDE_MS 4000
#define TOAST_MS 3000
#define FRAME_BUFFERS 3
#define FRAME_MAX_W 1024
#define FRAME_MAX_H 600

enum { VIEW_LIST = 0, VIEW_PLAYER };

static const char *const T_TITLE = "视频";
static const char *const T_SCANNING = "正在扫描视频…";
static const char *const T_EMPTY = "未检测到视频文件";
static const char *const T_PARK1 = "行车中，禁止观看视频";
static const char *const T_PARK2 = "停车后可继续观看";
static const char *const T_MODE_QUEUE = "顺序";
static const char *const T_MODE_ONE = "单曲";
static const char *const T_MODE_RANDOM = "随机";
static const char *const T_NOT_READY = "视频服务未就绪";
static const char *const T_SKIPPED = "已跳过不支持的视频";
static const char *const T_FAILED = "无法播放该视频";
static const char *const T_NO_SOUND = "音频不支持，仅播放画面";
static const char *const T_NO_AUDIO_DEVICE = "音频设备不可用，仅播放画面";
static const char *const T_NO_SEEK = "该视频不支持拖动";

static const struct {
    int reason;
    const char *text;
} reason_texts[] = {
    {3, "分辨率过高，无法播放"},
    {4, "码率过高，无法播放"},
    {5, "帧率过高，无法播放"},
    {6, "视频编码不支持"},
    {7, "视频档次不支持"},
    {8, "无法解析该视频"},
    {2, "文件中没有视频"},
    {9, "音频码率不支持"},
    {10, "音频采样率不支持"},
    {11, "音频编码不支持"},
    {12, "音频档次不支持"},
    {13, "音频声道数不支持"},
    {14, "无法解析该音频"},
    {16, "视频解码失败"},
    {17, "音频解码失败"},
    {18, "解码出错"},
    {19, "播放服务异常"},
    {20, "显示层不可用"},
    {21, "音频设备不可用"},
    {22, "播放服务不可用"},
    {15, "该视频不支持拖动"},
    {1, "无法打开该视频"}
};

static lv_font_t s_body_font;
static lv_font_t s_title_font;

#define VF_BODY (&s_body_font)
#define VF_TITLE (&s_title_font)

typedef struct {
    char scan_root[MEDIA_VIDEO_PATH_MAX];
    void (*back_cb)(void);
    lv_obj_t *scr;
    lv_obj_t *header;
    lv_obj_t *btn_back;
    lv_obj_t *lbl_title;
    lv_obj_t *lbl_count;
    lv_obj_t *lbl_backend;
    lv_obj_t *list;
    lv_obj_t *empty;
    lv_obj_t *player;
    lv_obj_t *img;
    lv_obj_t *bar;
    lv_obj_t *btn_play;
    lv_obj_t *lbl_play;
    lv_obj_t *btn_mode;
    lv_obj_t *lbl_mode;
    lv_obj_t *slider;
    lv_obj_t *lbl_pos;
    lv_obj_t *lbl_dur;
    lv_obj_t *parking;
    lv_obj_t *toast;
    lv_obj_t *toast_lbl;
    lv_timer_t *timer;
    lv_timer_t *frame_timer;
    lv_obj_t **rows;
    int rows_cap;
    int loaded;
    int total;
    uint32_t revision;
    int view;
    bool dragging;
    bool entered;
    bool hole_open;
    lv_opa_t bottom_opa;
    bool bar_visible;
    uint32_t bar_hide_at;
    uint32_t toast_until;
    int last_skipped;
    uint32_t last_reason_seq;
    int last_backend;
    char last_path[MEDIA_VIDEO_PATH_MAX];
    int last_index;
    media_video_state_t last_state;
    pthread_mutex_t fm;
    uint8_t *fbuf[FRAME_BUFFERS];
    int f_back;
    int f_ready;
    int f_shown;
    int f_w;
    int f_h;
    int f_stride;
    int f_fmt;
    bool f_new;
    lv_image_dsc_t dsc;
} ui_t;

static ui_t S;

lv_obj_t *ui_Video;

int ui_Video_missing_glyphs(const char *text)
{
    int missing = 0;
    const char *p = text;
    while (p && *p) {
        uint32_t cp;
        lv_font_glyph_dsc_t g;
        unsigned char c = (unsigned char)*p;
        int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
        cp = c < 0x80 ? c : (n == 2 ? c & 31 : n == 3 ? c & 15 : c & 7);
        for (int i = 1; i < n && p[i]; i++) cp = (cp << 6) | ((unsigned char)p[i] & 63);
        p += n;
        if (cp < 32) continue;
        if (!lv_font_get_glyph_dsc(&s_body_font, &g, cp, 0) || !lv_font_get_glyph_dsc(&s_title_font, &g, cp, 0))
            missing++;
    }
    return missing;
}

const char *const *ui_Video_strings(int *count)
{
    static const char *list[40];
    int n = 0;
    list[n++] = T_TITLE;
    list[n++] = T_SCANNING;
    list[n++] = T_EMPTY;
    list[n++] = T_PARK1;
    list[n++] = T_PARK2;
    list[n++] = T_MODE_QUEUE;
    list[n++] = T_MODE_ONE;
    list[n++] = T_MODE_RANDOM;
    list[n++] = T_NOT_READY;
    list[n++] = T_SKIPPED;
    list[n++] = T_FAILED;
    list[n++] = T_NO_SOUND;
    list[n++] = T_NO_AUDIO_DEVICE;
    list[n++] = T_NO_SEEK;
    for (size_t i = 0; i < sizeof(reason_texts) / sizeof(reason_texts[0]) && n < 40; i++)
        list[n++] = reason_texts[i].text;
    *count = n;
    return list;
}

static const char *notice_text(int reason)
{
    if ((reason >= 9 && reason <= 14) || reason == 17) return T_NO_SOUND;
    if (reason == 21) return T_NO_AUDIO_DEVICE;
    if (reason == 15) return T_NO_SEEK;
    return NULL;
}

static const char *reason_text(int reason)
{
    for (size_t i = 0; i < sizeof(reason_texts) / sizeof(reason_texts[0]); i++)
        if (reason_texts[i].reason == reason) return reason_texts[i].text;
    return T_FAILED;
}

static void format_time(char *buf, size_t cap, int ms)
{
    int s = ms < 0 ? 0 : ms / 1000;
    if (s >= 3600) snprintf(buf, cap, "%d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    else snprintf(buf, cap, "%02d:%02d", s / 60, s % 60);
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

static lv_obj_t *make_button(lv_obj_t *parent, int x, int y, int w, int h, const char *text,
                             const lv_font_t *font, lv_color_t color, lv_event_cb_t cb, lv_obj_t **label_out)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_t *l;
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(b, h / 2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(b, V_RAISED, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    l = make_label(b, text, font, color);
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    if (label_out) *label_out = l;
    return b;
}

static void show_toast(const char *text)
{
    lv_label_set_text(S.toast_lbl, text);
    lv_obj_remove_flag(S.toast, LV_OBJ_FLAG_HIDDEN);
    S.toast_until = lv_tick_get() + TOAST_MS;
}

static void set_bar_visible(bool on)
{
    S.bar_visible = on;
    if (on) {
        lv_obj_remove_flag(S.bar, LV_OBJ_FLAG_HIDDEN);
        S.bar_hide_at = lv_tick_get() + BAR_HIDE_MS;
    } else {
        lv_obj_add_flag(S.bar, LV_OBJ_FLAG_HIDDEN);
    }
}

static void open_hole(bool on)
{
    lv_obj_t *bottom = lv_layer_bottom();
    if (!bottom || on == S.hole_open) return;
    if (on) {
        S.bottom_opa = lv_obj_get_style_bg_opa(bottom, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(bottom, LV_OPA_TRANSP, LV_PART_MAIN);
    } else {
        lv_obj_set_style_bg_opa(bottom, S.bottom_opa, LV_PART_MAIN);
    }
    S.hole_open = on;
}

static void set_view(int view)
{
    S.view = view;
    open_hole(view == VIEW_PLAYER);
    if (view == VIEW_LIST) {
        lv_obj_remove_flag(S.list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(S.player, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(S.scr, LV_OPA_COVER, 0);
        lv_obj_remove_flag(S.header, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(S.lbl_title, T_TITLE);
        lv_obj_add_flag(S.lbl_backend, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(S.lbl_count, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(S.list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(S.empty, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(S.player, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(S.scr, LV_OPA_TRANSP, 0);
        lv_obj_add_flag(S.lbl_count, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(S.lbl_backend, LV_OBJ_FLAG_HIDDEN);
        set_bar_visible(true);
    }
}

static void update_row_style(int index, bool playing)
{
    lv_obj_t *row;
    if (index < 0 || index >= S.rows_cap || !S.rows[index]) return;
    row = S.rows[index];
    lv_obj_set_style_bg_color(row, playing ? V_ACCENT_BG : V_PANEL, 0);
    lv_obj_set_style_border_width(row, playing ? 2 : 0, 0);
    lv_obj_set_style_border_color(row, V_ACCENT, 0);
}

static void on_row_clicked(lv_event_t *e)
{
    int index = (int)(intptr_t)lv_event_get_user_data(e);
    int rc = media_video_play_index(index, S.revision);
    if (rc == 0) {
        set_view(VIEW_PLAYER);
    } else if (rc == -EAGAIN) {
        S.revision = 0;
    }
}

static void append_rows(int upto)
{
    media_video_item_t items[LIST_CHUNK];
    char last_folder[MEDIA_VIDEO_NAME_MAX] = "";
    uint32_t rev = 0;
    while (S.loaded < upto && S.loaded < S.total) {
        int want = upto - S.loaded;
        if (want > LIST_CHUNK) want = LIST_CHUNK;
        int n = media_video_get_items(S.loaded, items, want, &rev);
        if (n <= 0) break;
        if (rev != S.revision) return;
        for (int i = 0; i < n; i++) {
            int index = S.loaded + i;
            lv_obj_t *row;
            const media_video_item_t *it = &items[i];
            if (index == 0 || strcmp(it->folder, last_folder) != 0) {
                if (index > 0 || i > 0 || 1) {
                    lv_obj_t *h = lv_obj_create(S.list);
                    lv_obj_remove_style_all(h);
                    lv_obj_set_size(h, LV_PCT(100), 40);
                    make_label(h, it->folder, VF_BODY, V_MUTED);
                }
                snprintf(last_folder, sizeof(last_folder), "%s", it->folder);
            }
            row = lv_obj_create(S.list);
            lv_obj_remove_style_all(row);
            lv_obj_set_size(row, LV_PCT(100), LIST_ROW_H);
            lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_radius(row, 12, 0);
            lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(row, V_PANEL, 0);
            {
                lv_obj_t *ic = make_label(row, LV_SYMBOL_VIDEO, VF_SYM, V_ACCENT);
                lv_obj_align(ic, LV_ALIGN_LEFT_MID, 22, 0);
                lv_obj_t *t = make_label(row, it->title, VF_BODY, V_TEXT);
                lv_obj_set_width(t, 780);
                lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
                lv_obj_align(t, LV_ALIGN_LEFT_MID, 70, 0);
                char sz[24];
                snprintf(sz, sizeof(sz), "%lld MB", (long long)(it->size / (1024 * 1024)));
                lv_obj_t *s = make_label(row, sz, VF_BODY, V_MUTED);
                lv_obj_align(s, LV_ALIGN_RIGHT_MID, -22, 0);
            }
            lv_obj_add_event_cb(row, on_row_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)index);
            if (index < S.rows_cap) S.rows[index] = row;
        }
        S.loaded += n;
    }
}

static void rebuild_list(const media_video_snapshot_t *snap)
{
    lv_obj_clean(S.list);
    free(S.rows);
    S.rows = NULL;
    S.rows_cap = 0;
    S.loaded = 0;
    S.total = snap->count;
    S.revision = snap->revision;
    if (snap->count > 0) {
        S.rows = (lv_obj_t **)calloc((size_t)snap->count, sizeof(lv_obj_t *));
        S.rows_cap = S.rows ? snap->count : 0;
    }
    append_rows(LIST_CHUNK);
    S.last_index = -2;
}

static void on_list_scroll(lv_event_t *e)
{
    (void)e;
    if (S.loaded < S.total && lv_obj_get_scroll_bottom(S.list) < 240) append_rows(S.loaded + LIST_CHUNK);
}

static void on_back(lv_event_t *e)
{
    (void)e;
    if (S.view == VIEW_PLAYER) {
        media_video_stop();
        set_view(VIEW_LIST);
        return;
    }
    if (S.back_cb) S.back_cb();
}

static void on_play(lv_event_t *e)
{
    (void)e;
    media_video_play_pause();
    set_bar_visible(true);
}

static void on_prev(lv_event_t *e)
{
    (void)e;
    media_video_previous();
    set_bar_visible(true);
}

static void on_next(lv_event_t *e)
{
    (void)e;
    media_video_next();
    set_bar_visible(true);
}

static void on_mode(lv_event_t *e)
{
    media_video_snapshot_t s;
    (void)e;
    media_video_get_snapshot(&s);
    media_video_set_repeat((media_video_repeat_t)(((int)s.repeat + 1) % 3));
    set_bar_visible(true);
}

static void on_list_button(lv_event_t *e)
{
    (void)e;
    media_video_stop();
    set_view(VIEW_LIST);
}

static void on_slider(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        S.dragging = true;
    } else if (c == LV_EVENT_VALUE_CHANGED && S.dragging) {
        char t[16];
        format_time(t, sizeof(t), (int)lv_slider_get_value(S.slider));
        lv_label_set_text(S.lbl_pos, t);
        S.bar_hide_at = lv_tick_get() + BAR_HIDE_MS;
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        if (S.dragging) media_video_seek((int)lv_slider_get_value(S.slider));
        S.dragging = false;
    }
}

static void on_player_click(lv_event_t *e)
{
    (void)e;
    set_bar_visible(!S.bar_visible);
}

static void on_frame(const uint8_t *data, int w, int h, int stride, int fmt, long long pts, void *user)
{
    uint8_t *dst;
    size_t bytes;
    (void)pts;
    (void)user;
    if (w <= 0 || h <= 0 || w > FRAME_MAX_W || h > FRAME_MAX_H || fmt != 1) return;
    pthread_mutex_lock(&S.fm);
    dst = S.fbuf[S.f_back];
    if (dst) {
        int row = w * 2;
        for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * row, data + (size_t)y * stride, (size_t)row);
        bytes = (size_t)row * h;
        (void)bytes;
        S.f_w = w;
        S.f_h = h;
        S.f_stride = row;
        S.f_fmt = fmt;
        S.f_ready = S.f_back;
        S.f_new = true;
        for (int i = 0; i < FRAME_BUFFERS; i++) {
            if (i != S.f_ready && i != S.f_shown) {
                S.f_back = i;
                break;
            }
        }
    }
    pthread_mutex_unlock(&S.fm);
}

static void drop_frame(void)
{
    if (!S.img) return;
    pthread_mutex_lock(&S.fm);
    S.f_new = false;
    pthread_mutex_unlock(&S.fm);
    lv_obj_add_flag(S.img, LV_OBJ_FLAG_HIDDEN);
}

void ui_Video_frame_tick(void)
{
    int idx;
    int w;
    int h;
    int stride;
    if (!S.img) return;
    pthread_mutex_lock(&S.fm);
    if (!S.f_new) {
        pthread_mutex_unlock(&S.fm);
        return;
    }
    S.f_new = false;
    idx = S.f_ready;
    w = S.f_w;
    h = S.f_h;
    stride = S.f_stride;
    S.f_shown = idx;
    pthread_mutex_unlock(&S.fm);
    memset(&S.dsc, 0, sizeof(S.dsc));
    S.dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    S.dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    S.dsc.header.w = (uint32_t)w;
    S.dsc.header.h = (uint32_t)h;
    S.dsc.header.stride = (uint32_t)stride;
    S.dsc.data_size = (uint32_t)stride * (uint32_t)h;
    S.dsc.data = S.fbuf[idx];
    lv_obj_set_size(S.img, w, h);
    lv_image_set_src(S.img, &S.dsc);
    lv_obj_center(S.img);
    lv_obj_remove_flag(S.img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(S.img);
}

static void update_player(const media_video_snapshot_t *s)
{
    char a[16];
    char b[16];
    lv_label_set_text(S.lbl_title, s->title[0] ? s->title : T_TITLE);
    lv_label_set_text(S.lbl_backend, s->backend == 2 ? "SW" : (s->backend == 1 ? "HW" : "--"));
    lv_label_set_text(S.lbl_play, s->state == MEDIA_VIDEO_STATE_PLAYING ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    lv_label_set_text(S.lbl_mode, s->repeat == MEDIA_VIDEO_REPEAT_ONE ? T_MODE_ONE
                                  : s->repeat == MEDIA_VIDEO_REPEAT_RANDOM ? T_MODE_RANDOM : T_MODE_QUEUE);
    if (!S.dragging) {
        int dur = s->duration_ms > 0 ? s->duration_ms : 1;
        lv_slider_set_range(S.slider, 0, dur);
        lv_slider_set_value(S.slider, s->position_ms > dur ? dur : s->position_ms, LV_ANIM_OFF);
        format_time(a, sizeof(a), s->position_ms);
        lv_label_set_text(S.lbl_pos, a);
    }
    format_time(b, sizeof(b), s->duration_ms);
    lv_label_set_text(S.lbl_dur, b);
    if (s->state != MEDIA_VIDEO_STATE_PLAYING) S.bar_hide_at = lv_tick_get() + BAR_HIDE_MS;
    if (S.bar_visible && s->state == MEDIA_VIDEO_STATE_PLAYING && !S.dragging &&
        (int32_t)(lv_tick_get() - S.bar_hide_at) >= 0)
        set_bar_visible(false);
}

void ui_Video_tick(void)
{
    media_video_snapshot_t s;
    if (!S.scr) return;
    media_video_poll();
    media_video_get_snapshot(&s);

    if (s.revision != S.revision || (int)s.count != S.total) rebuild_list(&s);
    if ((S.last_backend == 2 && s.backend != 2) || strcmp(s.path, S.last_path) != 0) drop_frame();
    S.last_backend = s.backend;
    snprintf(S.last_path, sizeof(S.last_path), "%s", s.path);
    if (S.view == VIEW_LIST) {
        char c[24];
        snprintf(c, sizeof(c), "%d", s.count);
        lv_label_set_text(S.lbl_count, c);
        if (s.count == 0) {
            lv_label_set_text(lv_obj_get_child(S.empty, 0), s.scanning ? T_SCANNING : T_EMPTY);
            lv_obj_remove_flag(S.empty, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(S.empty, LV_OBJ_FLAG_HIDDEN);
        }
        if (S.last_index != s.index) {
            update_row_style(S.last_index, false);
            update_row_style(s.index, s.state == MEDIA_VIDEO_STATE_PLAYING || s.state == MEDIA_VIDEO_STATE_PAUSED);
            S.last_index = s.index;
        }
    } else {
        update_player(&s);
        if (s.state == MEDIA_VIDEO_STATE_STOPPED && s.path[0] == '\0') set_view(VIEW_LIST);
    }

    if (!s.can_watch) lv_obj_remove_flag(S.parking, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(S.parking, LV_OBJ_FLAG_HIDDEN);

    if (s.skipped != S.last_skipped) {
        show_toast(s.state == MEDIA_VIDEO_STATE_ERROR ? reason_text(s.reason) : T_SKIPPED);
        S.last_skipped = s.skipped;
    } else if (s.state == MEDIA_VIDEO_STATE_ERROR && S.last_state != MEDIA_VIDEO_STATE_ERROR) {
        show_toast(reason_text(s.reason));
    } else if (s.reason_seq != S.last_reason_seq && s.state != MEDIA_VIDEO_STATE_ERROR && notice_text(s.reason)) {
        show_toast(notice_text(s.reason));
    }
    S.last_reason_seq = s.reason_seq;
    S.last_state = s.state;
    if (!lv_obj_has_flag(S.toast, LV_OBJ_FLAG_HIDDEN) && (int32_t)(lv_tick_get() - S.toast_until) >= 0)
        lv_obj_add_flag(S.toast, LV_OBJ_FLAG_HIDDEN);
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    ui_Video_tick();
}

static void frame_cb(lv_timer_t *t)
{
    (void)t;
    ui_Video_frame_tick();
}

void ui_Video_set_scan_root(const char *path)
{
    snprintf(S.scan_root, sizeof(S.scan_root), "%s", path ? path : "");
}

void ui_Video_set_back_callback(void (*cb)(void))
{
    S.back_cb = cb;
}

void ui_Video_screen_init(lv_obj_t **screen)
{
    lv_obj_t *p;
    s_body_font = video_font_20;
    s_body_font.fallback = VIDEO_FALLBACK_GET();
    s_title_font = video_font_32;
    s_title_font.fallback = VIDEO_FALLBACK_GET();
    memset(&S.scr, 0, sizeof(S) - offsetof(ui_t, scr));
    pthread_mutex_init(&S.fm, NULL);
    for (int i = 0; i < FRAME_BUFFERS; i++) S.fbuf[i] = (uint8_t *)calloc((size_t)FRAME_MAX_W * FRAME_MAX_H, 2);
    S.f_back = 0;
    S.f_ready = -1;
    S.f_shown = -1;
    S.last_index = -2;
    S.last_state = MEDIA_VIDEO_STATE_IDLE;
    if (!S.scan_root[0]) snprintf(S.scan_root, sizeof(S.scan_root), "/media");

    S.scr = lv_obj_create(NULL);
    lv_obj_remove_flag(S.scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(S.scr, V_BG, 0);
    lv_obj_set_style_bg_opa(S.scr, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(S.scr, 0, 0);

    S.list = lv_obj_create(S.scr);
    lv_obj_remove_style_all(S.list);
    lv_obj_set_pos(S.list, 0, V_HEADER_H);
    lv_obj_set_size(S.list, V_SCREEN_W, V_SCREEN_H - V_HEADER_H);
    lv_obj_set_flex_flow(S.list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_left(S.list, 24, 0);
    lv_obj_set_style_pad_right(S.list, 24, 0);
    lv_obj_set_style_pad_bottom(S.list, 16, 0);
    lv_obj_set_style_pad_row(S.list, 8, 0);
    lv_obj_add_flag(S.list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(S.list, LV_DIR_VER);
    lv_obj_add_event_cb(S.list, on_list_scroll, LV_EVENT_SCROLL, NULL);

    S.empty = lv_obj_create(S.scr);
    lv_obj_remove_style_all(S.empty);
    lv_obj_set_size(S.empty, V_SCREEN_W, 200);
    lv_obj_set_pos(S.empty, 0, 220);
    lv_obj_center(make_label(S.empty, T_SCANNING, VF_TITLE, V_MUTED));

    S.player = lv_obj_create(S.scr);
    lv_obj_remove_style_all(S.player);
    lv_obj_set_size(S.player, V_SCREEN_W, V_SCREEN_H);
    lv_obj_set_pos(S.player, 0, 0);
    lv_obj_add_flag(S.player, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(S.player, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(S.player, on_player_click, LV_EVENT_CLICKED, NULL);
    S.img = lv_image_create(S.player);
    lv_obj_add_flag(S.img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.img, LV_OBJ_FLAG_CLICKABLE);

    S.bar = lv_obj_create(S.player);
    lv_obj_remove_style_all(S.bar);
    lv_obj_set_size(S.bar, V_SCREEN_W, 120);
    lv_obj_set_pos(S.bar, 0, V_SCREEN_H - 120);
    lv_obj_add_flag(S.bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(S.bar, V_BG, 0);
    lv_obj_set_style_bg_opa(S.bar, LV_OPA_80, 0);
    S.slider = lv_slider_create(S.bar);
    lv_obj_set_pos(S.slider, 120, 18);
    lv_obj_set_size(S.slider, 784, 10);
    lv_slider_set_range(S.slider, 0, 1);
    lv_obj_set_style_bg_color(S.slider, V_LINE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(S.slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(S.slider, V_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(S.slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(S.slider, V_TEXT, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(S.slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_ext_click_area(S.slider, 24);
    lv_obj_add_event_cb(S.slider, on_slider, LV_EVENT_ALL, NULL);
    S.lbl_pos = make_label(S.bar, "00:00", VF_BODY, V_TEXT);
    lv_obj_set_pos(S.lbl_pos, 28, 6);
    S.lbl_dur = make_label(S.bar, "00:00", VF_BODY, V_MUTED);
    lv_obj_set_pos(S.lbl_dur, 924, 6);
    make_button(S.bar, 330, 44, 64, 64, LV_SYMBOL_PREV, VF_ICON, V_TEXT, on_prev, NULL);
    S.btn_play = make_button(S.bar, 432, 38, 80, 76, LV_SYMBOL_PLAY, VF_ICON, V_ACCENT, on_play, &S.lbl_play);
    make_button(S.bar, 550, 44, 64, 64, LV_SYMBOL_NEXT, VF_ICON, V_TEXT, on_next, NULL);
    S.btn_mode = make_button(S.bar, 40, 48, 110, 56, T_MODE_QUEUE, VF_BODY, V_MUTED, on_mode, &S.lbl_mode);
    make_button(S.bar, 850, 48, 130, 56, LV_SYMBOL_LIST, VF_ICON, V_MUTED, on_list_button, NULL);

    S.header = lv_obj_create(S.scr);
    lv_obj_remove_style_all(S.header);
    lv_obj_set_size(S.header, V_SCREEN_W, V_HEADER_H);
    lv_obj_set_pos(S.header, 0, 0);
    lv_obj_set_style_bg_color(S.header, V_BG, 0);
    lv_obj_set_style_bg_opa(S.header, LV_OPA_COVER, 0);
    S.btn_back = make_button(S.header, 12, 0, 72, V_HEADER_H, LV_SYMBOL_LEFT, VF_ICON, V_TEXT, on_back, NULL);
    S.lbl_title = make_label(S.header, T_TITLE, VF_TITLE, V_TEXT);
    lv_obj_set_width(S.lbl_title, 760);
    lv_label_set_long_mode(S.lbl_title, LV_LABEL_LONG_DOT);
    lv_obj_align(S.lbl_title, LV_ALIGN_LEFT_MID, 100, 0);
    S.lbl_count = make_label(S.header, "0", VF_BODY, V_MUTED);
    lv_obj_align(S.lbl_count, LV_ALIGN_RIGHT_MID, -28, 0);
    S.lbl_backend = make_label(S.header, "--", VF_BODY, V_ACCENT);
    lv_obj_align(S.lbl_backend, LV_ALIGN_RIGHT_MID, -28, 0);
    lv_obj_add_flag(S.lbl_backend, LV_OBJ_FLAG_HIDDEN);

    S.parking = lv_obj_create(S.scr);
    lv_obj_remove_style_all(S.parking);
    lv_obj_set_pos(S.parking, 0, V_HEADER_H);
    lv_obj_set_size(S.parking, V_SCREEN_W, V_SCREEN_H - V_HEADER_H);
    lv_obj_add_flag(S.parking, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(S.parking, V_BG, 0);
    lv_obj_set_style_bg_opa(S.parking, LV_OPA_COVER, 0);
    p = make_label(S.parking, T_PARK1, VF_TITLE, V_TEXT);
    lv_obj_align(p, LV_ALIGN_CENTER, 0, -30);
    p = make_label(S.parking, T_PARK2, VF_BODY, V_MUTED);
    lv_obj_align(p, LV_ALIGN_CENTER, 0, 30);
    lv_obj_add_flag(S.parking, LV_OBJ_FLAG_HIDDEN);

    S.toast = lv_obj_create(S.scr);
    lv_obj_remove_style_all(S.toast);
    lv_obj_set_size(S.toast, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(S.toast, V_RAISED, 0);
    lv_obj_set_style_bg_opa(S.toast, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(S.toast, 24, 0);
    lv_obj_set_style_pad_hor(S.toast, 28, 0);
    lv_obj_set_style_pad_ver(S.toast, 14, 0);
    S.toast_lbl = make_label(S.toast, "", VF_BODY, V_TEXT);
    lv_obj_align(S.toast, LV_ALIGN_BOTTOM_MID, 0, -150);
    lv_obj_add_flag(S.toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(S.toast, LV_OBJ_FLAG_FLOATING);

    S.timer = lv_timer_create(tick_cb, 100, NULL);
    S.frame_timer = lv_timer_create(frame_cb, 33, NULL);
    set_view(VIEW_LIST);
    ui_Video = S.scr;
    *screen = S.scr;
}

void ui_Video_screen_destroy(void)
{
    if (!S.scr) return;
    if (S.entered) ui_Video_on_leave();
    open_hole(false);
    lv_timer_delete(S.timer);
    lv_timer_delete(S.frame_timer);
    free(S.rows);
    for (int i = 0; i < FRAME_BUFFERS; i++) free(S.fbuf[i]);
    pthread_mutex_destroy(&S.fm);
    memset(&S, 0, sizeof(S));
    ui_Video = NULL;
}

void ui_Video_on_enter(void)
{
    int rc;
    media_video_snapshot_t s;
    if (!S.scr) return;
    S.entered = true;
    media_video_get_snapshot(&s);
    S.last_skipped = s.skipped;
    S.last_reason_seq = s.reason_seq;
    S.last_state = s.state;
    rc = media_video_select(true);
    if (rc != 0) {
        show_toast(T_NOT_READY);
        return;
    }
    media_video_set_window(0, 0, V_SCREEN_W, V_SCREEN_H);
    media_video_set_frame_sink(on_frame, NULL, 1, FRAME_MAX_W, FRAME_MAX_H);
    media_video_set_scan_root(S.scan_root);
    media_video_get_snapshot(&s);
    if (s.count == 0 && !s.scanning) media_video_rescan();
    set_view(VIEW_LIST);
    S.revision = (uint32_t)-1;
}

void ui_Video_on_leave(void)
{
    if (!S.scr || !S.entered) return;
    S.entered = false;
    media_video_select(false);
    set_view(VIEW_LIST);
}
