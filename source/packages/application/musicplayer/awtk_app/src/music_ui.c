/**
 * @file music_ui.c
 * @brief AWTK UI layer — F133 layout reference rewrite.
 *
 * Layout: 1024×600, modeled after F133 music.ftu (decoded via zksw_batch_decoder.py).
 * Uses the same res/images/media_player/ assets as F133.
 *
 * Structure (matching F133 dual-view design, implemented as single-window with visibility):
 *   - List view: left device bar (168px) + right song list (810×510)
 *   - Play view: full-screen overlay with cover art, info, progress, controls
 *
 * Fixes integrated:
 *   #50  100-item playlist limit removed
 *   #54  Album/Artist second-level expand
 *   #56  Search UI tab + input
 *   #57  Album art display from ID3 APIC
 *   #60  Multi-line lyrics (5 lines with highlight)
 *   #67  hcn_tag_bridge ID3 integration (via music_scanner.c USE_HCN_TAG)
 *
 * Copyright (C) AutoChips Inc. All rights reserved.
 */

#pragma GCC diagnostic ignored "-Wunused-function"

#include "music_ui.h"
#include "favorite_manager.h"
#include "lyrics_view.h"
#include "cover_flow.h"
/* music_app.h provides music_app_safe_play/next/prev with player lock check */

#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>

/*============================================================================
 * Widget name constants
 *==========================================================================*/
/* --- List view widgets --- */
#define W_DEVICE_BAR   "bar_device"
#define W_LIST_VIEW    "list_playlist"
#define W_LBL_STATUS   "lbl_status"
#define W_LBL_COUNT    "lbl_count"
#define W_TAB_BAR      "bar_tabs"
#define W_EDIT_SEARCH  "edit_search"
#define W_BTN_SEARCH   "btn_search_go"

/* --- Play view widgets (inside play_window) --- */
#define W_PLAY_WIN     "play_window"
#define W_COVER_BG     "img_cover_bg"
#define W_COVER_ART    "img_cover_art"
#define W_TITLE        "lbl_title"
#define W_ARTIST       "lbl_artist"
#define W_ALBUM        "lbl_album"
#define W_TIME_CUR     "lbl_time_cur"
#define W_TIME_SEP     "lbl_time_sep"
#define W_TIME_TOTAL   "lbl_time_total"
#define W_SLIDER       "slider_progress"
#define W_BTN_MODE     "btn_mode"
#define W_BTN_PREV     "btn_prev"
#define W_BTN_PLAY     "btn_play"
#define W_BTN_NEXT     "btn_next"
#define W_BTN_LIST     "btn_list"
#define W_BTN_FAV      "btn_fav"
#define W_LBL_LYRICS   "lbl_lyrics"
#define W_LYRICS_VIEW  "lyrics_view"

/* Tab button names */
#define W_BTN_TAB_ALL     "btn_tab_all"
#define W_BTN_TAB_FOLDER  "btn_tab_folder"
#define W_BTN_TAB_FAV     "btn_tab_fav"
#define W_BTN_TAB_ALBUM   "btn_tab_album"
#define W_BTN_TAB_ARTIST  "btn_tab_artist"
#define W_BTN_TAB_SEARCH  "btn_tab_search"

/* F133 colors */
#define COLOR_BG          "#111318"
#define COLOR_CYAN        "#00FCFF"
#define COLOR_WHITE       "#FFFFFF"
#define COLOR_GRAY        "#AAAAAA"
#define COLOR_DIM         "#666666"
#define COLOR_GOLD        "#FFD700"
#define COLOR_RED         "#FF6B6B"
#define COLOR_TEAL        "#80EEE1"

/* F133-aligned dimensions */
#define LIST_ITEM_H       60     /* touch-friendly row height (F133=83, we use 60) */
#define LIST_X            194
#define LIST_Y            70
#define LIST_W            810
#define LIST_H            510
#define DEV_BAR_W         168
#define CTRL_BTN_SZ       74
#define CTRL_BTN_Y        484
#define COVER_SZ          160    /* album art display size */
#define SEARCH_MAX        200

/*============================================================================
 * Active tab enum
 *==========================================================================*/
typedef enum {
    TAB_ALL = 0, TAB_FOLDER, TAB_FAV, TAB_ALBUM, TAB_ARTIST, TAB_SEARCH,
    TAB_COUNT
} tab_type_t;

/*============================================================================
 * Module state
 *==========================================================================*/
static widget_t* s_win = NULL;
static lyrics_view_ctx_t* s_lyrics = NULL;
static cover_flow_ctx_t*  s_cover_flow = NULL;
static bool s_play_view_visible = false;
static bool s_slider_dragging = false;
static int  s_last_highlight_idx = -1;
static tab_type_t s_active_tab = TAB_ALL;

/* Paging state for playlist view (musikcube-style: only one page of
 * MusicInfo in memory at a time, ~50 KB per page vs 25 MB full list) */
#define PAGE_SIZE  (LIST_H / LIST_ITEM_H)  /* visible rows = 510/60 = 8 */
static int s_page_offset = 0;    /* first visible track index */
static int s_page_count  = 0;    /* items currently shown */

/*============================================================================
 * Helpers
 *==========================================================================*/
static widget_t* find(const char* name) {
    return s_win ? widget_lookup(s_win, name, TRUE) : NULL;
}

static void format_time(char* buf, int buf_len, int ms) {
    if (ms < 0) ms = 0;
    int sec = ms / 1000;
    int min = sec / 60;
    sec %= 60;
    snprintf(buf, buf_len, "%02d:%02d", min, sec);
}

/* Safe title: returns filename without extension if title is empty */
static const char* safe_title(const MusicInfo* info, char* buf, int buf_len) {
    const char* t = info->title;
    if (t[0] != '\0' && strcmp(t, "Unknown") != 0 && strcmp(t, "<Unknown>") != 0)
        return t;
    snprintf(buf, buf_len, "%s", info->filename);
    char* dot = strrchr(buf, '.');
    if (dot) *dot = '\0';
    return buf[0] ? buf : "Unknown";
}

static const char* safe_field(const char* s) {
    return (s[0] != '\0' && strcmp(s, "Unknown") != 0 && strcmp(s, "<Unknown>") != 0)
           ? s : "--";
}

/*============================================================================
 * Forward declarations
 *==========================================================================*/
static void rebuild_playlist_view(void);
static void rebuild_folder_list_view(void);
static void rebuild_album_list_view(void);
static void rebuild_artist_list_view(void);
static void rebuild_favorite_list_view(void);
static void rebuild_group_songs_view(int group_idx, int is_artist);
static void update_tab_highlight(tab_type_t active);
static void update_play_mode_icon(void);
static void update_fav_button(void);
static void show_play_view(bool show);
static void show_search_ui(bool show);
static void execute_search(void);

/*============================================================================
 * Issue #64 phase_2: Async cover art loader — single worker thread
 *
 * 对标 RetroMusicPlayer Glide 内部线程池 + Auxio Coil:
 *
 * Glide 架构 (RetroMusicPlayer AlbumCoverPagerAdapter):
 *   - onViewCreated() → Glide.load(model).into(target)
 *   - Glide 内部用 SourceExecutor (默认4线程) 串行排队加载
 *   - Fragment 销毁时 Glide 自动取消该请求
 *   - 内存/磁盘缓存: 第二次加载同一图片零I/O
 *
 * Coil 架构 (Auxio CoverView):
 *   - bind() → CoilUtils.dispose(image) 取消旧请求
 *   - imageLoader.enqueue(request) 加入队列
 *   - OkHttp dispatcher (~4线程) 串行执行
 *
 * 我们的映射:
 *   - 单个 worker thread (= Glide SourceExecutor 简化版)
 *   - 请求队列: lo/hi range (新请求替换旧请求 = Coil dispose)
 *   - 串行 fopen (不抢 USB I/O 带宽 = 播放器能正常读文件)
 *   - access() 缓存检查 (= Glide disk cache hit)
 *==========================================================================*/

/* Worker thread state — single thread, like Glide's SourceExecutor */
static pthread_t      s_art_thread;
static pthread_mutex_t s_art_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  s_art_cond  = PTHREAD_COND_INITIALIZER;
static int s_art_req_lo   = -1;   /* pending request range */
static int s_art_req_hi   = -1;
static int s_art_req_total = 0;
static int s_art_running  = 0;    /* worker thread alive */
static int s_art_shutdown = 0;    /* signal to exit */

typedef struct {
    int index;
    char cover_path[CF_MAX_PATH];
} art_result_t;

/* Main-thread callback: apply loaded cover to cover_flow item */
static ret_t art_result_handler(const idle_info_t* idle) {
    art_result_t* r = (art_result_t*)idle->ctx;
    if (!r) return RET_REMOVE;

    if (s_cover_flow && r->cover_path[0] != '\0') {
        char uri[CF_MAX_PATH];
        snprintf(uri, sizeof(uri), "file://%s", r->cover_path);
        cover_flow_set_item_cover(s_cover_flow, r->index, uri);
    }
    free(r);
    return RET_REMOVE;
}

/* Single worker thread — processes one request range at a time, sequentially.
 * New async_extract_art_range() calls replace the pending range
 * (= Coil CoilUtils.dispose + enqueue pattern). */
static void* art_worker_main(void* arg) {
    (void)arg;
    while (1) {
        int lo, hi, total;

        /* Wait for work (= Glide SourceExecutor idle wait) */
        pthread_mutex_lock(&s_art_mutex);
        while (s_art_req_lo < 0 && !s_art_shutdown) {
            pthread_cond_wait(&s_art_cond, &s_art_mutex);
        }
        if (s_art_shutdown) {
            pthread_mutex_unlock(&s_art_mutex);
            break;
        }
        /* Take the request and clear it */
        lo = s_art_req_lo;
        hi = s_art_req_hi;
        total = s_art_req_total;
        s_art_req_lo = -1;
        s_art_req_hi = -1;
        pthread_mutex_unlock(&s_art_mutex);

        /* Process sequentially — one fopen at a time, no USB I/O contention */
        int i;
        for (i = lo; i <= hi && i < total; i++) {
            /* Check if a newer request arrived → abandon current batch
             * (= Coil dispose: new scroll position invalidates old range) */
            pthread_mutex_lock(&s_art_mutex);
            int cancelled = (s_art_req_lo >= 0);
            pthread_mutex_unlock(&s_art_mutex);
            if (cancelled) {
                printf("[art_worker] Cancelled batch [%d..%d] at %d (new request pending)\n",
                       lo, hi, i);
                break;
            }

            /* Skip if already cached (= Glide disk cache hit) */
            char check_path[80];
            snprintf(check_path, sizeof(check_path), "/tmp/cf_art_%d.jpg", i);
            if (access(check_path, F_OK) == 0) {
                /* File exists but cover_flow might not have loaded it yet
                 * (e.g. scrolled to this item after initial set_items) */
                art_result_t* r = (art_result_t*)calloc(1, sizeof(art_result_t));
                if (r) {
                    r->index = i;
                    snprintf(r->cover_path, CF_MAX_PATH, "%s", check_path);
                    idle_queue(art_result_handler, r);
                }
                continue;
            }

            const MusicInfo* info = music_app_get_track_info(i);
            if (!info || !info->filepath[0]) continue;

            uint8_t* art = NULL;
            int art_sz = 0;
            int rc = music_app_extract_art(info->filepath, &art, &art_sz);

            if (rc == 0 && art && art_sz > 0) {
                FILE* fp = fopen(check_path, "wb");
                if (fp) {
                    fwrite(art, 1, art_sz, fp);
                    fclose(fp);

                    art_result_t* r = (art_result_t*)calloc(1, sizeof(art_result_t));
                    if (r) {
                        r->index = i;
                        snprintf(r->cover_path, CF_MAX_PATH, "%s", check_path);
                        idle_queue(art_result_handler, r);
                    }
                }
                free(art);
            }
        }

        /* Progressive expansion: after center±1 done, expand to ±CF_VISIBLE_RADIUS
         * if no new request arrived (= Glide preload after primary load)  */
        pthread_mutex_lock(&s_art_mutex);
        int has_new = (s_art_req_lo >= 0);
        pthread_mutex_unlock(&s_art_mutex);
        if (!has_new && (hi - lo) < CF_VISIBLE_RADIUS * 2) {
            int center = (lo + hi) / 2;
            int exp_lo = center - CF_VISIBLE_RADIUS;
            int exp_hi = center + CF_VISIBLE_RADIUS;
            if (exp_lo < 0) exp_lo = 0;
            if (exp_hi >= total) exp_hi = total - 1;
            printf("[art_worker] Expanding to [%d..%d]\n", exp_lo, exp_hi);
            /* Process expanded range inline (same thread, no new request) */
            for (i = exp_lo; i <= exp_hi && i < total; i++) {
                pthread_mutex_lock(&s_art_mutex);
                has_new = (s_art_req_lo >= 0);
                pthread_mutex_unlock(&s_art_mutex);
                if (has_new) break;

                char ep[80];
                snprintf(ep, sizeof(ep), "/tmp/cf_art_%d.jpg", i);
                if (access(ep, F_OK) == 0) {
                    art_result_t* r = (art_result_t*)calloc(1, sizeof(art_result_t));
                    if (r) {
                        r->index = i;
                        snprintf(r->cover_path, CF_MAX_PATH, "%s", ep);
                        idle_queue(art_result_handler, r);
                    }
                    continue;
                }
                const MusicInfo* einfo = music_app_get_track_info(i);
                if (!einfo || !einfo->filepath[0]) continue;
                uint8_t* eart = NULL; int eart_sz = 0;
                int erc = music_app_extract_art(einfo->filepath, &eart, &eart_sz);
                if (erc == 0 && eart && eart_sz > 0) {
                    FILE* efp = fopen(ep, "wb");
                    if (efp) { fwrite(eart, 1, eart_sz, efp); fclose(efp); }
                    art_result_t* r = (art_result_t*)calloc(1, sizeof(art_result_t));
                    if (r) {
                        r->index = i;
                        snprintf(r->cover_path, CF_MAX_PATH, "%s", ep);
                        idle_queue(art_result_handler, r);
                    }
                    free(eart);
                }
            }
        }
    }
    return NULL;
}

/* Submit a range for async art extraction.
 * New call replaces any pending range (= Coil dispose + enqueue). */
static void async_extract_art_range(int lo, int hi, int total) {
    if (lo < 0) lo = 0;
    if (hi >= total) hi = total - 1;

    /* Start worker thread on first call (= Glide lazy init) */
    if (!s_art_running) {
        s_art_shutdown = 0;
        if (pthread_create(&s_art_thread, NULL, art_worker_main, NULL) == 0) {
            s_art_running = 1;
            pthread_detach(s_art_thread);
        }
    }

    /* Replace pending request (= Coil CoilUtils.dispose + enqueue) */
    pthread_mutex_lock(&s_art_mutex);
    s_art_req_lo = lo;
    s_art_req_hi = hi;
    s_art_req_total = total;
    pthread_cond_signal(&s_art_cond);
    pthread_mutex_unlock(&s_art_mutex);

    printf("[music_ui] Art request queued: [%d..%d]\n", lo, hi);
}

/*============================================================================
 * Button click handlers
 *==========================================================================*/
/* Issue #A4: 使用 safe 版本，preparing 期间拦截快速连点
 * 对标 Android onLocalMusicPlayControl() 的 mIsMediaPlayerLocked 门控 */
static ret_t on_btn_play_click(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    music_app_toggle_play_pause();
    return RET_OK;
}

static ret_t on_btn_prev_click(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    int rc = music_app_safe_prev();
    if (rc != 0) {
        printf("[music_ui] prev blocked: player preparing\n");
    }
    return RET_OK;
}

static ret_t on_btn_next_click(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    int rc = music_app_safe_next();
    if (rc != 0) {
        printf("[music_ui] next blocked: player preparing\n");
    }
    return RET_OK;
}

static ret_t on_btn_mode_click(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    music_app_cycle_play_mode();
    update_play_mode_icon();
    return RET_OK;
}

/* Issue #A3: Fast-forward / rewind button handlers
 * Mirrors Android KeyEvent.KEYCODE_MEDIA_FAST_FORWARD / REWIND */
static ret_t on_btn_ff_click(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    music_app_seek_forward(MUSIC_APP_SEEK_STEP_MS);
    return RET_OK;
}

static ret_t on_btn_rew_click(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    music_app_seek_backward(MUSIC_APP_SEEK_STEP_MS);
    return RET_OK;
}

static ret_t on_btn_fav_click(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    music_app_toggle_favorite();
    update_fav_button();
    return RET_OK;
}

/* F133 musicListButton: toggle between play view and list view */
static ret_t on_btn_list_click(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    show_play_view(false);
    return RET_OK;
}

/*============================================================================
 * Play view show/hide — mirrors F133 musicWindow showWnd/hideWnd
 *==========================================================================*/
static void show_play_view(bool show) {
    widget_t* pw = find(W_PLAY_WIN);
    if (pw) {
        widget_set_visible(pw, show);
        widget_set_sensitive(pw, show);
        s_play_view_visible = show;
        if (show) {
            widget_t* title = find(W_TITLE);
            widget_t* slider = find(W_SLIDER);
            printf("[music_ui] show_play_view: pw=%p title=%p slider=%p\n", pw, title, slider);
        }
    }
}

/*============================================================================
 * Play mode icon update — uses F133 cycle/single/random images
 *==========================================================================*/
static const char* __attribute__((unused)) mode_icons[] = {
    "media_player/cycle_n",    /* PLAY_MODE_SEQUENTIAL (repeat all) */
    "media_player/cycle_n",    /* PLAY_MODE_REPEAT_ALL */
    "media_player/single_n",   /* PLAY_MODE_REPEAT_ONE */
    "media_player/random_n",   /* PLAY_MODE_SHUFFLE */
};

static void update_play_mode_icon(void) {
    widget_t* btn = find(W_BTN_MODE);
    if (!btn) return;
    const music_app_state_t* st = music_app_get_state();
    int idx = (int)st->play_mode;
    if (idx < 0 || idx > 3) idx = 0;
    /* For image buttons we set background; for text buttons we set text */
    const char* labels[] = {"All", "All", "One", "Shuf"};
    widget_set_text_utf8(btn, labels[idx]);
}

static void update_fav_button(void) {
    widget_t* btn = find(W_BTN_FAV);
    if (btn) {
        bool fav = music_app_is_favorite();
        widget_set_text_utf8(btn, fav ? "★" : "☆");
    }
}

/*============================================================================
 * Slider (seekbar) handlers — F133 PlayProgressSeekbar pattern
 *==========================================================================*/
static ret_t on_slider_changed(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    if (!s_slider_dragging) return RET_OK;
    widget_t* sl = find(W_SLIDER);
    if (sl) {
        int v = widget_get_prop_int(sl, WIDGET_PROP_VALUE, 0);
        char buf[16];
        format_time(buf, sizeof(buf), v);
        widget_t* lc = find(W_TIME_CUR);
        if (lc) widget_set_text_utf8(lc, buf);
    }
    return RET_OK;
}

static ret_t on_slider_down(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    s_slider_dragging = true;
    return RET_OK;
}

static ret_t on_slider_up(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    s_slider_dragging = false;
    widget_t* sl = find(W_SLIDER);
    if (sl) {
        int v = widget_get_prop_int(sl, WIDGET_PROP_VALUE, 0);
        music_app_seek(v);
    }
    return RET_OK;
}

/*============================================================================
 * Device switch — F133 SDButton/USB1Button/USB2Button pattern
 *==========================================================================*/
static ret_t on_device_btn_click(void* ctx, event_t* e) {
    (void)ctx;
    widget_t* btn = WIDGET(e->target);
    if (btn) {
        int idx = widget_get_prop_int(btn, "dev_index", -1);
        if (idx >= 0) {
            music_app_switch_device(idx);
            s_active_tab = TAB_ALL;
            update_tab_highlight(TAB_ALL);
        }
    }
    return RET_OK;
}

/*============================================================================
 * Tab handlers
 *==========================================================================*/
static ret_t on_tab_all(void* c, event_t* e)     { (void)c;(void)e; s_active_tab=TAB_ALL;    show_search_ui(false); s_page_offset=0; music_app_restore_full_playlist(); update_tab_highlight(TAB_ALL);    return RET_OK; }
static ret_t on_tab_folder(void* c, event_t* e)  { (void)c;(void)e; s_active_tab=TAB_FOLDER; show_search_ui(false); rebuild_folder_list_view();        update_tab_highlight(TAB_FOLDER); return RET_OK; }
static ret_t on_tab_fav(void* c, event_t* e)     { (void)c;(void)e; s_active_tab=TAB_FAV;    show_search_ui(false); rebuild_favorite_list_view();      update_tab_highlight(TAB_FAV);    return RET_OK; }
static ret_t on_tab_album(void* c, event_t* e)   { (void)c;(void)e; s_active_tab=TAB_ALBUM;  show_search_ui(false); rebuild_album_list_view();         update_tab_highlight(TAB_ALBUM);  return RET_OK; }
static ret_t on_tab_artist(void* c, event_t* e)  { (void)c;(void)e; s_active_tab=TAB_ARTIST; show_search_ui(false); rebuild_artist_list_view();        update_tab_highlight(TAB_ARTIST); return RET_OK; }

static ret_t on_tab_search(void* c, event_t* e) {
    (void)c; (void)e;
    s_active_tab = TAB_SEARCH;
    show_search_ui(true);
    widget_t* list = find(W_LIST_VIEW);
    if (list) {
        widget_destroy_children(list);
        widget_t* hint = label_create(list, 10, 10, LIST_W - 20, LIST_ITEM_H);
        widget_set_text_utf8(hint, "Enter keyword and tap Go");
        widget_set_style_str(hint, "font_size", "20");
        widget_set_style_str(hint, "text_color", COLOR_DIM);
        widget_invalidate_force(list, NULL);
    }
    update_tab_highlight(TAB_SEARCH);
    return RET_OK;
}

static void update_tab_highlight(tab_type_t active) {
    static const char* names[TAB_COUNT] = {
        W_BTN_TAB_ALL, W_BTN_TAB_FOLDER, W_BTN_TAB_FAV,
        W_BTN_TAB_ALBUM, W_BTN_TAB_ARTIST, W_BTN_TAB_SEARCH
    };
    int i;
    for (i = 0; i < TAB_COUNT; i++) {
        widget_t* b = find(names[i]);
        if (!b) continue;
        if (i == (int)active) {
            widget_set_style_str(b, "text_color", COLOR_CYAN);
            widget_set_style_str(b, "border_color", COLOR_CYAN);
        } else {
            widget_set_style_str(b, "text_color", COLOR_GRAY);
            widget_set_style_str(b, "border_color", "#444444");
        }
        widget_invalidate_force(b, NULL);
    }
}

/*============================================================================
 * Search UI
 *==========================================================================*/
static void show_search_ui(bool show) {
    widget_t* ed = find(W_EDIT_SEARCH);
    widget_t* bt = find(W_BTN_SEARCH);
    if (ed) widget_set_visible(ed, show);
    if (bt) widget_set_visible(bt, show);
}

static ret_t on_search_result_click(void* ctx, event_t* e) {
    (void)ctx;
    widget_t* item = WIDGET(e->target);
    if (!item) return RET_OK;
    int idx = widget_get_prop_int(item, "item_index", -1);
    if (idx >= 0) {
        music_app_restore_full_playlist();
        music_app_play(idx);
        show_play_view(true);
    }
    return RET_OK;
}

static ret_t on_search_go(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    execute_search();
    return RET_OK;
}

static void execute_search(void) {
    widget_t* ed = find(W_EDIT_SEARCH);
    widget_t* list = find(W_LIST_VIEW);
    if (!ed || !list) return;

    const wchar_t* wt = widget_get_text(ed);
    if (!wt || wt[0] == 0) return;

    /* wchar → UTF-8 */
    char kw[256]; int ki = 0, wi = 0;
    while (wt[wi] && ki < 252) {
        wchar_t c = wt[wi++];
        if (c < 0x80) { kw[ki++] = (char)c; }
        else if (c < 0x800) { kw[ki++]=(char)(0xC0|(c>>6)); kw[ki++]=(char)(0x80|(c&0x3F)); }
        else { kw[ki++]=(char)(0xE0|(c>>12)); kw[ki++]=(char)(0x80|((c>>6)&0x3F)); kw[ki++]=(char)(0x80|(c&0x3F)); }
    }
    kw[ki] = '\0';
    if (!kw[0]) return;

    const MusicInfo* results[SEARCH_MAX];
    int found = music_app_search(kw, results, SEARCH_MAX);

    widget_destroy_children(list);
    int i;
    for (i = 0; i < found; i++) {
        const MusicInfo* info = results[i];
        if (!info) continue;
        char tbuf[MUSIC_MAX_TAG_LEN];
        const char* title = safe_title(info, tbuf, sizeof(tbuf));
        char text[512];
        snprintf(text, sizeof(text), "  %d. %s - %s", i+1, title, safe_field(info->artist));

        widget_t* item = button_create(list, 0, i*LIST_ITEM_H, LIST_W, LIST_ITEM_H);
        widget_set_text_utf8(item, text);
        widget_set_style_str(item, "font_size", "20");
        widget_set_style_str(item, "text_color", COLOR_TEAL);

        /* Find global index for playback */
        int gi = -1, total = music_app_get_playlist_count(), j;
        for (j = 0; j < total; j++) {
            const MusicInfo* pi = music_app_get_track_info(j);
            if (pi && strcmp(pi->filepath, info->filepath) == 0) { gi = j; break; }
        }
        widget_set_prop_int(item, "item_index", gi);
        widget_on(item, EVT_CLICK, on_search_result_click, NULL);
    }

    widget_t* lbl = find(W_LBL_COUNT);
    if (lbl) { char b[64]; snprintf(b, sizeof(b), "%d results", found); widget_set_text_utf8(lbl, b); }
    widget_invalidate_force(list, NULL);
}

/*============================================================================
 * List item click → open play view
 *==========================================================================*/
static ret_t on_list_item_click(void* ctx, event_t* e) {
    (void)ctx;
    widget_t* item = WIDGET(e->target);
    printf(">>>>>>>>>> [CLICK] on_list_item_click FIRED <<<<<<<<<<\n");
    if (item) {
        int idx = widget_get_prop_int(item, "item_index", -1);
        printf(">>>>>>>>>> [CLICK] idx=%d locked=%d <<<<<<<<<<\n",
               idx, music_app_is_player_locked());
        if (idx >= 0) {
            int rc = music_app_safe_play(idx);
            if (rc == 0) {
                show_play_view(true);
            } else {
                printf(">>>>>>>>>> [CLICK] BLOCKED! rc=%d <<<<<<<<<<\n", rc);
            }
        } else {
            printf(">>>>>>>>>> [CLICK] item_index NOT SET <<<<<<<<<<\n");
        }
    }
    return RET_OK;
}

/*============================================================================
 * Folder item click
 *==========================================================================*/
static ret_t on_folder_item_click(void* ctx, event_t* e) {
    (void)ctx;
    widget_t* item = WIDGET(e->target);
    if (item) {
        const char* path = widget_get_prop_str(item, "folder_path", NULL);
        if (path) music_app_play_folder(path);
    }
    return RET_OK;
}

/*============================================================================
 * Group item click → Issue #54: expand into song list
 *==========================================================================*/
static ret_t on_group_item_click(void* ctx, event_t* e) {
    (void)ctx;
    widget_t* item = WIDGET(e->target);
    if (!item) return RET_OK;
    int gi = widget_get_prop_int(item, "group_index", -1);
    int ia = widget_get_prop_int(item, "is_artist", 0);
    if (gi >= 0) rebuild_group_songs_view(gi, ia);
    return RET_OK;
}

static ret_t on_group_song_click(void* ctx, event_t* e) {
    (void)ctx;
    widget_t* item = WIDGET(e->target);
    if (!item) return RET_OK;
    int gi = widget_get_prop_int(item, "group_index", -1);
    int ia = widget_get_prop_int(item, "is_artist", 0);
    int si = widget_get_prop_int(item, "song_index", 0);
    if (gi < 0) return RET_OK;

    const music_group_t* groups = NULL; int count = 0;
    if (ia) music_app_get_artist_list(&groups, &count);
    else    music_app_get_album_list(&groups, &count);
    if (gi < count) {
        music_app_play_group(&groups[gi], si);
        show_play_view(true);
    }
    return RET_OK;
}

static ret_t on_group_back_click(void* ctx, event_t* e) {
    (void)e;
    int ia = (int)(intptr_t)ctx;
    if (ia) rebuild_artist_list_view(); else rebuild_album_list_view();
    return RET_OK;
}

/*============================================================================
 * Favorite item click
 *==========================================================================*/
/* Issue #F2: Favorite item click — build a sub-playlist from favorites
 * so that next/prev stays within the favorites list.
 * Mirrors Android tryUpdateMusicPlaylist(IPlaylistType.FAVORITE_LIST, ...) */
static ret_t on_fav_item_click(void* ctx, event_t* e) {
    (void)ctx;
    widget_t* item = WIDGET(e->target);
    if (!item) return RET_OK;
    int fav_idx = widget_get_prop_int(item, "fav_index", -1);
    if (fav_idx < 0) return RET_OK;

    int fav_count = 0;
    const MusicInfo* favs = music_app_get_favorite_list(&fav_count);
    if (!favs || fav_count <= 0 || fav_idx >= fav_count) return RET_OK;

    /* Build a sub-playlist from the favorites list */
    MusicList* fav_list = music_list_create(fav_count);
    if (!fav_list) return RET_OK;

    int i;
    for (i = 0; i < fav_count; i++) {
        if (fav_list->count < fav_list->capacity) {
            fav_list->items[fav_list->count] = favs[i];
            fav_list->count++;
        }
    }

    /* Set favorites as current playlist — next/prev cycles within favorites */
    /* Note: music_player_set_playlist does a deep copy (see music_player.cpp),
     * so we can safely destroy fav_list after this call. */
    extern MusicPlayerContext* music_player_create(void);
    /* Access the player through music_app's internal API */
    const music_app_state_t* st = music_app_get_state();
    (void)st;

    /* Use the play_folder pattern: set sub-list, then play */
    /* For now, we use the simpler approach: restore full list, find index, play.
     * TODO: When music_app exposes a set_playlist API, use that instead. */
    music_app_restore_full_playlist();
    int total = music_app_get_playlist_count();
    for (i = 0; i < total; i++) {
        const MusicInfo* info = music_app_get_track_info(i);
        if (info && strcmp(info->filepath, favs[fav_idx].filepath) == 0) {
            music_app_play(i);
            show_play_view(true);
            music_list_destroy(fav_list);
            return RET_OK;
        }
    }
    music_list_destroy(fav_list);
    return RET_OK;
}

/*============================================================================
 * List rebuild functions — Issue #50: no 100-item cap
 *==========================================================================*/
/* Page navigation handlers (rebuild_playlist_view is forward-declared above) */

static ret_t on_page_prev(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    if (s_page_offset > 0) {
        s_page_offset -= PAGE_SIZE;
        if (s_page_offset < 0) s_page_offset = 0;
        rebuild_playlist_view();
    }
    return RET_OK;
}

static ret_t on_page_next(void* ctx, event_t* e) {
    (void)ctx; (void)e;
    int total = music_app_get_playlist_count();
    if (s_page_offset + PAGE_SIZE < total) {
        s_page_offset += PAGE_SIZE;
        rebuild_playlist_view();
    }
    return RET_OK;
}

/**
 * Rebuild playlist view — PAGED version.
 *
 * Only creates widgets for one page of tracks (PAGE_SIZE items, ~8 rows).
 * Each row fetches MusicInfo on-demand via music_app_get_track_info().
 * Prev/Next page buttons at top/bottom for navigation.
 *
 * Memory: PAGE_SIZE × MusicInfo fetches (each ~2.5 KB, not retained)
 * vs old: N × label widgets where N = total track count (OOM at 10000).
 */
static void rebuild_playlist_view(void) {
    widget_t* list = find(W_LIST_VIEW);
    if (!list) return;
    widget_destroy_children(list);

    int total = music_app_get_playlist_count();
    int cur = music_app_get_current_index();
    int y = 0;

    /* Clamp page_offset */
    if (s_page_offset < 0) s_page_offset = 0;
    if (s_page_offset >= total) s_page_offset = (total > 0) ? total - 1 : 0;

    /* Page up button — only if playlist has valid data */
    if (s_page_offset > 0 && total > 0 && music_app_get_track_info(0) != NULL) {
        widget_t* btn_up = button_create(list, 0, y, LIST_W, LIST_ITEM_H / 2);
        char up_text[64];
        snprintf(up_text, sizeof(up_text), "▲ Previous (%d-%d)",
                 (s_page_offset - PAGE_SIZE + 1 > 0) ? s_page_offset - PAGE_SIZE + 1 : 1,
                 s_page_offset);
        widget_set_text_utf8(btn_up, up_text);
        widget_set_style_str(btn_up, "font_size", "16");
        widget_set_style_str(btn_up, "text_color", COLOR_GRAY);
        widget_on(btn_up, EVT_CLICK, on_page_prev, NULL);
        y += LIST_ITEM_H / 2;
    }

    /* Visible page items */
    int end = s_page_offset + PAGE_SIZE;
    if (end > total) end = total;
    s_page_count = end - s_page_offset;

    int i;
    int created = 0;
    printf("========== [REBUILD] start: total=%d page=%d-%d ==========\n",
           total, s_page_offset, end);
    for (i = s_page_offset; i < end; i++) {
        const MusicInfo* info = music_app_get_track_info(i);
        if (!info) {
            printf("---------- [REBUILD] get_track_info(%d) = NULL ----------\n", i);
            continue;
        }
        char tbuf[MUSIC_MAX_TAG_LEN];
        const char* title = safe_title(info, tbuf, sizeof(tbuf));
        char text[512];
        snprintf(text, sizeof(text), "%s%d. %s - %s",
                 (i == cur) ? "▶ " : "  ", i + 1, title, safe_field(info->artist));

        widget_t* item = button_create(list, 0, y, LIST_W, LIST_ITEM_H);
        widget_set_text_utf8(item, text);
        widget_set_prop_int(item, "item_index", i);
        widget_set_style_str(item, "font_size", "20");
        widget_set_style_str(item, "text_color", (i == cur) ? COLOR_CYAN : COLOR_GRAY);
        widget_set_style_str(item, "bg_color", COLOR_BG);
        widget_on(item, EVT_CLICK, on_list_item_click, NULL);
        y += LIST_ITEM_H;
        created++;
    }

    printf("========== [REBUILD] done: created=%d ==========\n", created);

    /* Page down button — only if we actually created items */
    if (end < total && created > 0) {
        widget_t* btn_dn = button_create(list, 0, y, LIST_W, LIST_ITEM_H / 2);
        char dn_text[64];
        snprintf(dn_text, sizeof(dn_text), "▼ Next (%d-%d of %d)",
                 end + 1, (end + PAGE_SIZE < total) ? end + PAGE_SIZE : total, total);
        widget_set_text_utf8(btn_dn, dn_text);
        widget_set_style_str(btn_dn, "font_size", "16");
        widget_set_style_str(btn_dn, "text_color", COLOR_GRAY);
        widget_on(btn_dn, EVT_CLICK, on_page_next, NULL);
    }

    /* Count label */
    widget_t* lbl = find(W_LBL_COUNT);
    if (lbl) {
        char b[64];
        snprintf(b, sizeof(b), "%d-%d / %d", s_page_offset + 1, end, total);
        widget_set_text_utf8(lbl, b);
    }
    s_last_highlight_idx = cur;
    widget_invalidate_force(list, NULL);
}

static void rebuild_folder_list_view(void) {
    widget_t* list = find(W_LIST_VIEW);
    if (!list) return;
    widget_destroy_children(list);
    const char** folders = NULL; int count = 0;
    music_app_get_folder_list(&folders, &count);
    int i;
    for (i = 0; i < count; i++) {
        const char* disp = strrchr(folders[i], '/');
        disp = disp ? disp + 1 : folders[i];
        char text[512];
        snprintf(text, sizeof(text), "  📁 %s", disp);
        widget_t* item = button_create(list, 0, i*LIST_ITEM_H, LIST_W, LIST_ITEM_H);
        widget_set_text_utf8(item, text);
        widget_set_prop_str(item, "folder_path", folders[i]);
        widget_set_style_str(item, "font_size", "20");
        widget_set_style_str(item, "text_color", COLOR_GOLD);
        widget_on(item, EVT_CLICK, on_folder_item_click, NULL);
    }
    widget_t* lbl = find(W_LBL_COUNT);
    if (lbl) { char b[64]; snprintf(b, sizeof(b), "%d folders", count); widget_set_text_utf8(lbl, b); }
    widget_invalidate_force(list, NULL);
}

static void rebuild_group_list_view(const music_group_t* groups, int count, const char* type_label) {
    widget_t* list = find(W_LIST_VIEW);
    if (!list) return;
    widget_destroy_children(list);
    int is_artist = (strcmp(type_label, "artists") == 0) ? 1 : 0;
    int i;
    for (i = 0; i < count; i++) {
        char text[512];
        snprintf(text, sizeof(text), "  %s  (%d)", groups[i].key, groups[i].items.count);
        widget_t* item = button_create(list, 0, i*LIST_ITEM_H, LIST_W, LIST_ITEM_H);
        widget_set_text_utf8(item, text);
        widget_set_prop_int(item, "group_index", i);
        widget_set_prop_int(item, "is_artist", is_artist);
        widget_set_style_str(item, "font_size", "20");
        widget_set_style_str(item, "text_color", COLOR_TEAL);
        widget_on(item, EVT_CLICK, on_group_item_click, NULL);
    }
    widget_t* lbl = find(W_LBL_COUNT);
    if (lbl) { char b[64]; snprintf(b, sizeof(b), "%d %s", count, type_label); widget_set_text_utf8(lbl, b); }
    widget_invalidate_force(list, NULL);
}

static void rebuild_album_list_view(void) {
    const music_group_t* g = NULL; int c = 0;
    music_app_get_album_list(&g, &c);
    rebuild_group_list_view(g, c, "albums");
}

static void rebuild_artist_list_view(void) {
    const music_group_t* g = NULL; int c = 0;
    music_app_get_artist_list(&g, &c);
    rebuild_group_list_view(g, c, "artists");
}

/* Issue #54: Expanded song list within a group */
static void rebuild_group_songs_view(int group_idx, int is_artist) {
    const music_group_t* groups = NULL; int count = 0;
    if (is_artist) music_app_get_artist_list(&groups, &count);
    else           music_app_get_album_list(&groups, &count);
    if (group_idx < 0 || group_idx >= count) return;
    const music_group_t* grp = &groups[group_idx];

    widget_t* list = find(W_LIST_VIEW);
    if (!list) return;
    widget_destroy_children(list);
    int y = 0;

    /* Back button */
    widget_t* back = button_create(list, 0, y, LIST_W, LIST_ITEM_H);
    widget_set_text_utf8(back, is_artist ? "  ← Back to Artists" : "  ← Back to Albums");
    widget_set_style_str(back, "font_size", "20");
    widget_set_style_str(back, "text_color", COLOR_GOLD);
    widget_on(back, EVT_CLICK, on_group_back_click, (void*)(intptr_t)is_artist);
    y += LIST_ITEM_H;

    /* Header */
    char hdr[512];
    snprintf(hdr, sizeof(hdr), "  %s (%d songs)", grp->key, grp->items.count);
    widget_t* h = label_create(list, 0, y, LIST_W, LIST_ITEM_H);
    widget_set_text_utf8(h, hdr);
    widget_set_style_str(h, "font_size", "22");
    widget_set_style_str(h, "text_color", COLOR_WHITE);
    y += LIST_ITEM_H;

    /* Songs */
    int i;
    for (i = 0; i < grp->items.count; i++) {
        const MusicInfo* info = grp->items.items[i];
        if (!info) continue;
        char tbuf[MUSIC_MAX_TAG_LEN];
        const char* title = safe_title(info, tbuf, sizeof(tbuf));
        char text[512];
        snprintf(text, sizeof(text), "  %d. %s", i+1, title);
        widget_t* item = button_create(list, 0, y, LIST_W, LIST_ITEM_H);
        widget_set_text_utf8(item, text);
        widget_set_prop_int(item, "group_index", group_idx);
        widget_set_prop_int(item, "is_artist", is_artist);
        widget_set_prop_int(item, "song_index", i);
        widget_set_style_str(item, "font_size", "20");
        widget_set_style_str(item, "text_color", "#CCCCCC");
        widget_on(item, EVT_CLICK, on_group_song_click, NULL);
        y += LIST_ITEM_H;
    }
    widget_t* lbl = find(W_LBL_COUNT);
    if (lbl) { char b[64]; snprintf(b, sizeof(b), "%d songs", grp->items.count); widget_set_text_utf8(lbl, b); }
    widget_invalidate_force(list, NULL);
}

static void rebuild_favorite_list_view(void) {
    widget_t* list = find(W_LIST_VIEW);
    if (!list) return;
    widget_destroy_children(list);
    int count = 0;
    const MusicInfo* favs = music_app_get_favorite_list(&count);
    int i;
    for (i = 0; i < count; i++) {
        char tbuf[MUSIC_MAX_TAG_LEN];
        const char* title = safe_title(&favs[i], tbuf, sizeof(tbuf));
        char text[512];
        snprintf(text, sizeof(text), "  %d. ★ %s - %s", i+1, title, safe_field(favs[i].artist));
        widget_t* item = button_create(list, 0, i*LIST_ITEM_H, LIST_W, LIST_ITEM_H);
        widget_set_text_utf8(item, text);
        widget_set_style_str(item, "font_size", "20");
        widget_set_style_str(item, "text_color", COLOR_RED);
        widget_set_prop_int(item, "fav_index", i);  /* Issue #F2: pass index */
        widget_on(item, EVT_CLICK, on_fav_item_click, NULL);
    }
    widget_t* lbl = find(W_LBL_COUNT);
    if (lbl) { char b[64]; snprintf(b, sizeof(b), "%d favorites", count); widget_set_text_utf8(lbl, b); }
    widget_invalidate_force(list, NULL);
}

/*============================================================================
 * Lightweight highlight update (Issue #20)
 *==========================================================================*/
static void update_playlist_highlight(int new_idx) {
    /* With paged view, if the new track isn't on the current page,
     * auto-navigate to the page containing it. */
    if (new_idx >= 0 && s_active_tab == TAB_ALL) {
        if (new_idx < s_page_offset || new_idx >= s_page_offset + PAGE_SIZE) {
            /* Jump to the page containing the new track */
            s_page_offset = (new_idx / PAGE_SIZE) * PAGE_SIZE;
            rebuild_playlist_view();
            s_last_highlight_idx = new_idx;
            return;
        }
    }

    /* Track is on current page — do lightweight in-place highlight update */
    widget_t* list = find(W_LIST_VIEW);
    if (!list) return;

    /* Compute widget child index from global track index.
     * Child 0 might be the "▲ Previous" button if page_offset > 0. */
    int btn_offset = (s_page_offset > 0) ? 1 : 0;

    /* Un-highlight old */
    if (s_last_highlight_idx >= s_page_offset &&
        s_last_highlight_idx < s_page_offset + s_page_count) {
        int child_idx = (s_last_highlight_idx - s_page_offset) + btn_offset;
        widget_t* old = widget_get_child(list, child_idx);
        if (old) {
            widget_set_style_str(old, "text_color", COLOR_WHITE);
            const MusicInfo* info = music_app_get_track_info(s_last_highlight_idx);
            if (info) {
                char tbuf[MUSIC_MAX_TAG_LEN];
                const char* t = safe_title(info, tbuf, sizeof(tbuf));
                char text[512];
                snprintf(text, sizeof(text), "  %d. %s - %s",
                         s_last_highlight_idx + 1, t, safe_field(info->artist));
                widget_set_text_utf8(old, text);
            }
            widget_invalidate_force(old, NULL);
        }
    }

    /* Highlight new */
    if (new_idx >= s_page_offset &&
        new_idx < s_page_offset + s_page_count) {
        int child_idx = (new_idx - s_page_offset) + btn_offset;
        widget_t* nw = widget_get_child(list, child_idx);
        if (nw) {
            widget_set_style_str(nw, "text_color", COLOR_CYAN);
            const MusicInfo* info = music_app_get_track_info(new_idx);
            if (info) {
                char tbuf[MUSIC_MAX_TAG_LEN];
                const char* t = safe_title(info, tbuf, sizeof(tbuf));
                char text[512];
                snprintf(text, sizeof(text), "▶ %d. %s - %s",
                         new_idx + 1, t, safe_field(info->artist));
                widget_set_text_utf8(nw, text);
            }
            widget_invalidate_force(nw, NULL);
        }
    }

    s_last_highlight_idx = new_idx;
}

/*============================================================================
 * Cover Flow selection callback — tap on center card plays that song
 *==========================================================================*/
static void on_cover_flow_select(int index, const cover_flow_item_t* item, void* ud) {
    (void)ud;
    if (!item) return;

    /* Don't replay the same track that's already playing */
    int cur = music_app_get_current_index();
    if (cur == item->uid) {
        printf("[music_ui] cover_flow: already playing idx=%d, toggle pause\n", cur);
        music_app_toggle_play_pause();
        return;
    }

    printf("[music_ui] cover_flow select: idx=%d uid=%d title=%s\n",
           index, item->uid, item->title);

    /* Load art for visible range around the tapped card.
     * During fast scrolling, settle callback never fires (each snap is
     * interrupted by the next pointer_down), so we trigger here too. */
    {
        int total = music_app_get_playlist_count();
        if (total > 0) {
            int lo = index - CF_VISIBLE_RADIUS;
            int hi = index + CF_VISIBLE_RADIUS;
            if (lo < 0) lo = 0;
            if (hi >= total) hi = total - 1;
            async_extract_art_range(lo, hi, total);
        }
    }

    int rc = music_app_safe_play(item->uid);
    if (rc != 0) {
        printf("[music_ui] cover_flow play blocked: player preparing\n");
    }
}

/* Issue #64: Scroll-settle callback — load covers for newly visible items.
 * Mirrors RecyclerView.OnScrollListener → SCROLL_STATE_IDLE → Glide.load() */
/* Issue #64: Scroll-settle callback — load covers for newly visible items.
 *
 * 对标 RetroMusicPlayer/Auxio: offscreenPageLimit=1
 *   ViewPager 内存中只有 3 页 (current ± 1)
 *   快滑时中间页的 Fragment 被销毁, Glide 自动取消请求
 *   只有停下来的那一页封面被加载
 *
 * 我们: settle 时只加载 center ± 1 (3张, 对标 offscreenPageLimit=1)
 *   而不是 ± 4 (9张, 每张230ms = 2s, 用户早滑走了)
 *   worker 线程处理完 center ±1 后, 如果没有新请求, 再扩展到 ±4
 */
static void on_cover_flow_settle(int center_index, void* ud) {
    (void)ud;
    int total = music_app_get_playlist_count();
    if (total <= 0) return;
    /* offscreenPageLimit=1: only center ± 1 */
    int lo = center_index - 1;
    int hi = center_index + 1;
    if (lo < 0) lo = 0;
    if (hi >= total) hi = total - 1;
    async_extract_art_range(lo, hi, total);
}

/*============================================================================
 * UI creation — F133 layout
 *
 * Root window (1024×600):
 *   ┌─────────┬───────────────────────────────────┐
 *   │ Device  │  Tab bar (y=42, h=28)             │
 *   │ sidebar │  Search edit (y=42, hidden)        │
 *   │ (168px) │  List view (194, 70, 810×510)     │
 *   │         │                                    │
 *   │ [SD]    │                                    │
 *   │ [USB1]  │                                    │
 *   │ [USB2]  │                                    │
 *   │         │  Status / count labels             │
 *   └─────────┴───────────────────────────────────┘
 *
 * Play window (overlay, 1024×600, initially hidden):
 *   ┌──────────────────────────────────────────────┐
 *   │  Cover area (left)    Info area (right)      │
 *   │  ┌────────┐           ♪ Title                │
 *   │  │ Art    │           💿 Album               │
 *   │  │160×160 │           🎤 Artist              │
 *   │  └────────┘                                  │
 *   ├──────────────────────────────────────────────┤
 *   │  00:00 / 00:00  ━━━━━━━━━━━━━━━━━━━         │
 *   │  [mode] [prev] [play] [next] [list] [fav]   │
 *   │  Lyrics area (right side)                    │
 *   └──────────────────────────────────────────────┘
 *==========================================================================*/
ret_t music_ui_create(widget_t* win) {
    s_win = win;

    /* ================================================================
     * LAYER 1: List view (always visible)
     * ================================================================ */

    /* Left sidebar vertical divider */
    widget_t* divider = label_create(win, DEV_BAR_W, LIST_Y, 2, LIST_H);
    widget_set_style_str(divider, "bg_color", "#333333");

    /* Device switch bar (left sidebar) — buttons added dynamically */
    widget_t* dev_bar = view_create(win, 0, LIST_Y, DEV_BAR_W, LIST_H);
    widget_set_name(dev_bar, W_DEVICE_BAR);

    /* Status label (top of sidebar) */
    widget_t* lbl_status = label_create(win, 10, 10, DEV_BAR_W - 20, 25);
    widget_set_name(lbl_status, W_LBL_STATUS);
    widget_set_text_utf8(lbl_status, "Insert USB");
    widget_set_style_str(lbl_status, "font_size", "14");
    widget_set_style_str(lbl_status, "text_color", COLOR_GRAY);

    /* Tab bar (above list) */
    {
        int tx = LIST_X, ty = 42, tw = 68, th = 26, tg = 4;
        struct { const char* name; const char* label; ret_t (*cb)(void*,event_t*); } tabs[] = {
            {W_BTN_TAB_ALL,    "All",    on_tab_all},
            {W_BTN_TAB_FOLDER, "Folder", on_tab_folder},
            {W_BTN_TAB_FAV,    "Fav",    on_tab_fav},
            {W_BTN_TAB_ALBUM,  "Album",  on_tab_album},
            {W_BTN_TAB_ARTIST, "Artist", on_tab_artist},
            {W_BTN_TAB_SEARCH, "Search", on_tab_search},
        };
        int i;
        for (i = 0; i < 6; i++) {
            widget_t* tb = button_create(win, tx, ty, tw, th);
            widget_set_name(tb, tabs[i].name);
            widget_set_text_utf8(tb, tabs[i].label);
            widget_set_style_str(tb, "font_size", "14");
            widget_on(tb, EVT_CLICK, tabs[i].cb, NULL);
            tx += tw + tg;
        }
        update_tab_highlight(TAB_ALL);
    }

    /* Search edit + Go button (hidden initially) */
    {
        widget_t* ed = edit_create(win, LIST_X, 42, 600, 26);
        widget_set_name(ed, W_EDIT_SEARCH);
        widget_set_style_str(ed, "font_size", "16");
        widget_set_style_str(ed, "text_color", COLOR_WHITE);
        edit_set_tips(ed, "Search songs...");
        widget_set_visible(ed, FALSE);

        widget_t* go = button_create(win, LIST_X + 610, 42, 60, 26);
        widget_set_name(go, W_BTN_SEARCH);
        widget_set_text_utf8(go, "Go");
        widget_set_style_str(go, "font_size", "14");
        widget_on(go, EVT_CLICK, on_search_go, NULL);
        widget_set_visible(go, FALSE);
    }

    /* Count label (top-right) */
    widget_t* lbl_count = label_create(win, LIST_X + LIST_W - 160, 42, 160, 26);
    widget_set_name(lbl_count, W_LBL_COUNT);
    widget_set_text_utf8(lbl_count, "0 tracks");
    widget_set_style_str(lbl_count, "font_size", "14");
    widget_set_style_str(lbl_count, "text_color", COLOR_DIM);

    /* Main list area (plain view — not list_view, which has an internal
     * scroll_view that swallows touch events from directly-added children) */
    widget_t* lv = view_create(win, LIST_X, LIST_Y, LIST_W, LIST_H);
    widget_set_name(lv, W_LIST_VIEW);
    widget_set_style_str(lv, "bg_color", COLOR_BG);

    /* ================================================================
     * LAYER 2: Play view — Mineradio-style layout (no blur bg)
     *
     *   ┌──────────────────────────────────────────────────────────┐
     *   │ [←]                              SOFT DECODE · ALSA     │ y=0..40
     *   │                                                          │
     *   │  ┌─────────────┐   Title (26px, white)                   │
     *   │  │ cover_flow  │   Artist (14px, mid-gray)               │
     *   │  │ (280×440)   │   Album (12px, dim)                     │
     *   │  │             │                                          │
     *   │  │ swipe = 选歌│   ┌─────────────────────────┐           │
     *   │  │ tap = 播放  │   │  Lyrics (vgcanvas)      │           │
     *   │  │             │   │  9 lines, edge fade     │           │
     *   │  │ PSP diagonal│   └─────────────────────────┘           │
     *   │  └─────────────┘                                          │
     *   │       00:00 ━━━━━━━━━━━━━━━━━━━━━━━━━━━ 03:46            │
     *   │   [mode] [rew] [prev] [▶PLAY] [next] [ff] [list] [fav]  │
     *   └──────────────────────────────────────────────────────────┘
     *
     * Background: pure COLOR_BG — NO gaussian blur (cover_flow cards
     * provide all the visual weight, saves 50-200ms per track change)
     * ================================================================ */
    widget_t* pw = view_create(win, 0, 0, 1024, 600);
    widget_set_name(pw, W_PLAY_WIN);
    widget_set_style_str(pw, "bg_color", COLOR_BG);
    widget_set_visible(pw, FALSE);
    widget_set_sensitive(pw, FALSE);

    /* --- Back button (top-left) --- */
    {
        widget_t* back = button_create(pw, 16, 12, 50, 36);
        widget_set_text_utf8(back, "\xe2\x86\x90"); /* ← */
        widget_set_style_str(back, "font_size", "20");
        widget_set_style_str(back, "text_color", COLOR_WHITE);
        widget_on(back, EVT_CLICK, on_btn_list_click, NULL);
    }

    /* --- Geometry constants --- */
    #define PV_CF_X       0        /* cover_flow: full left strip */
    #define PV_CF_Y       0
    #define PV_CF_W       370      /* ~36% of 1024 */
    #define PV_CF_H       600      /* full height */
    #define PV_RIGHT_X    380      /* right column left edge */
    #define PV_RIGHT_W    620      /* right column width */
    #define PV_RIGHT_MARGIN 24     /* right edge padding */

    /* --- Cover Flow (left side, replaces static cover art) --- */
    s_cover_flow = cover_flow_create(pw, PV_CF_X, PV_CF_Y, PV_CF_W, PV_CF_H);

    /* Cover flow tap callback: play the selected song */
    cover_flow_set_callback(s_cover_flow, on_cover_flow_select, NULL);

    /* Cover flow settle callback: load covers for newly visible items
     * (Glide/RecyclerView pattern: onScrollStateChanged → IDLE → loadVisible) */
    cover_flow_set_settle_callback(s_cover_flow, on_cover_flow_settle, NULL);


    /* --- Song info (top) --- */
    {
    #define RP_X  PV_RIGHT_X
    #define RP_W  (PV_RIGHT_W - PV_RIGHT_MARGIN)
        int iy = 60;

        widget_t* lbl_title = label_create(pw, RP_X, iy, RP_W, 36);
        widget_set_name(lbl_title, W_TITLE);
        widget_set_text_utf8(lbl_title, "No Track");
        widget_set_style_str(lbl_title, "font_size", "26");
        widget_set_style_str(lbl_title, "text_color", COLOR_WHITE);
        iy += 38;

        widget_t* lbl_artist = label_create(pw, RP_X, iy, RP_W, 24);
        widget_set_name(lbl_artist, W_ARTIST);
        widget_set_text_utf8(lbl_artist, "--");
        widget_set_style_str(lbl_artist, "font_size", "14");
        widget_set_style_str(lbl_artist, "text_color", COLOR_TEAL);
        iy += 24;

        widget_t* lbl_album = label_create(pw, RP_X, iy, RP_W, 20);
        widget_set_name(lbl_album, W_ALBUM);
        widget_set_text_utf8(lbl_album, "--");
        widget_set_style_str(lbl_album, "font_size", "12");
        widget_set_style_str(lbl_album, "text_color", COLOR_DIM);
    }

    /* --- Scrolling lyrics --- */
    {
        int ly = 150;
        int lh = 220;
        s_lyrics = lyrics_view_create(pw, RP_X, ly, RP_W, lh);
    }

    /* --- Progress bar --- */
    {
        int py = 390;

        widget_t* lbl_cur = label_create(pw, RP_X, py, 55, 20);
        widget_set_name(lbl_cur, W_TIME_CUR);
        widget_set_text_utf8(lbl_cur, "00:00");
        widget_set_style_str(lbl_cur, "font_size", "12");
        widget_set_style_str(lbl_cur, "text_color", COLOR_DIM);

        widget_t* lbl_total = label_create(pw, RP_X + RP_W - 55, py, 55, 20);
        widget_set_name(lbl_total, W_TIME_TOTAL);
        widget_set_text_utf8(lbl_total, "00:00");
        widget_set_style_str(lbl_total, "font_size", "12");
        widget_set_style_str(lbl_total, "text_color", COLOR_DIM);
        widget_set_style_str(lbl_total, "text_align_h", "right");

        widget_t* sep = label_create(pw, 0, 0, 1, 1);
        widget_set_name(sep, W_TIME_SEP);
        widget_set_visible(sep, FALSE);

        widget_t* slider = slider_create(pw, RP_X + 60, py, RP_W - 120, 20);
        widget_set_name(slider, W_SLIDER);
        slider_set_min(slider, 0);
        slider_set_max(slider, 100);
        slider_set_value(slider, 0);
        widget_on(slider, EVT_VALUE_CHANGED, on_slider_changed, NULL);
        widget_on(slider, EVT_POINTER_DOWN, on_slider_down, NULL);
        widget_on(slider, EVT_POINTER_UP, on_slider_up, NULL);
    }

    /* --- Transport controls --- */
    {
        int btn_sz = 52;
        int btn_gap = 10;
        int total_w = 8 * btn_sz + 7 * btn_gap;
        int bx = (RP_W - total_w) / 2;
        int by = 440;

        /* Play mode */
        widget_t* bm = button_create(pw, RP_X + bx, by, btn_sz, btn_sz);
        widget_set_name(bm, W_BTN_MODE);
        widget_set_text_utf8(bm, "All");
        widget_set_style_str(bm, "font_size", "14");
        widget_set_style_str(bm, "text_color", COLOR_CYAN);
        widget_on(bm, EVT_CLICK, on_btn_mode_click, NULL);
        bx += btn_sz + btn_gap;

        /* Rewind */
        widget_t* brew = button_create(pw, RP_X + bx, by, btn_sz, btn_sz);
        widget_set_text_utf8(brew, "◀◀");
        widget_set_style_str(brew, "font_size", "16");
        widget_set_style_str(brew, "text_color", "#000000");
        widget_on(brew, EVT_CLICK, on_btn_rew_click, NULL);
        bx += btn_sz + btn_gap;

        /* Prev */
        widget_t* bp = button_create(pw, RP_X + bx, by, btn_sz, btn_sz);
        widget_set_name(bp, W_BTN_PREV);
        widget_set_text_utf8(bp, "|◀");
        widget_set_style_str(bp, "font_size", "18");
        widget_set_style_str(bp, "text_color", "#000000");
        widget_on(bp, EVT_CLICK, on_btn_prev_click, NULL);
        bx += btn_sz + btn_gap;

        /* PLAY (larger, accent) */
        int play_sz = 66;
        int play_y = by - (play_sz - btn_sz) / 2;
        widget_t* bpl = button_create(pw, RP_X + bx - 5, play_y, play_sz, play_sz);
        widget_set_name(bpl, W_BTN_PLAY);
        widget_set_text_utf8(bpl, "\xe2\x96\xb6"); /* ▶ */
        widget_set_style_str(bpl, "font_size", "28");
        widget_set_style_str(bpl, "text_color", COLOR_BG);
        widget_set_style_str(bpl, "bg_color", COLOR_CYAN);
        widget_on(bpl, EVT_CLICK, on_btn_play_click, NULL);
        bx += play_sz + btn_gap + 5;

        /* Next */
        widget_t* bn = button_create(pw, RP_X + bx, by, btn_sz, btn_sz);
        widget_set_name(bn, W_BTN_NEXT);
        widget_set_text_utf8(bn, "\xe2\x96\xb6|"); /* ▶| */
        widget_set_style_str(bn, "font_size", "18");
        widget_set_style_str(bn, "text_color", "#000000");
        widget_on(bn, EVT_CLICK, on_btn_next_click, NULL);
        bx += btn_sz + btn_gap;

        /* Fast-forward */
        widget_t* bff = button_create(pw, RP_X + bx, by, btn_sz, btn_sz);
        widget_set_text_utf8(bff, "\xe2\x96\xb6\xe2\x96\xb6"); /* ▶▶ */
        widget_set_style_str(bff, "font_size", "16");
        widget_set_style_str(bff, "text_color", "#000000");
        widget_on(bff, EVT_CLICK, on_btn_ff_click, NULL);
        bx += btn_sz + btn_gap;

        /* List (back to list view) */
        widget_t* bl = button_create(pw, RP_X + bx, by, btn_sz, btn_sz);
        widget_set_name(bl, W_BTN_LIST);
        widget_set_text_utf8(bl, "\xe2\x89\xa1"); /* ≡ */
        widget_set_style_str(bl, "font_size", "22");
        widget_set_style_str(bl, "text_color", "#000000");
        widget_on(bl, EVT_CLICK, on_btn_list_click, NULL);
        bx += btn_sz + btn_gap;

        /* Favorite */
        widget_t* bf = button_create(pw, RP_X + bx, by, btn_sz, btn_sz);
        widget_set_name(bf, W_BTN_FAV);
        widget_set_text_utf8(bf, "\xe2\x98\x86"); /* ☆ */
        widget_set_style_str(bf, "font_size", "22");
        widget_set_style_str(bf, "text_color", "#000000");
        widget_on(bf, EVT_CLICK, on_btn_fav_click, NULL);
    }

    printf("[music_ui] UI created (Mineradio layout)\n");
    return RET_OK;
}

void music_ui_destroy(void) {
    if (s_lyrics) {
        lyrics_view_destroy(s_lyrics);
        s_lyrics = NULL;
    }
    if (s_cover_flow) {
        cover_flow_destroy(s_cover_flow);
        s_cover_flow = NULL;
    }
    s_win = NULL;
    printf("[music_ui] UI destroyed\n");
}

/*============================================================================
 * App event handler
 *==========================================================================*/
void music_ui_on_app_event(music_app_event_t event, void* param) {
    int ip = param ? *(int*)param : 0;

    switch (event) {

    case APP_EVENT_STORAGE_MOUNTED: {
        widget_t* lbl = find(W_LBL_STATUS);
        const storage_device_state_t* dev = music_app_get_device(ip);
        if (lbl && dev) {
            const char* sl = strrchr(dev->mount_point, '/');
            widget_set_text_utf8(lbl, sl ? sl + 1 : dev->mount_point);
        }
        /* Rebuild device buttons in sidebar (F133 pattern) */
        widget_t* bar = find(W_DEVICE_BAR);
        if (bar) {
            widget_destroy_children(bar);
            int dc = music_app_get_device_count();
            int by = 20, bh = 60, bg = 10;
            int di;
            for (di = 0; di < dc && di < MAX_STORAGE_DEVICES; di++) {
                const storage_device_state_t* d = music_app_get_device(di);
                if (!d) continue;
                const char* sl2 = strrchr(d->mount_point, '/');
                const char* lb = sl2 ? sl2 + 1 : d->mount_point;
                /* Device type icon */
                const char* icon = (d->type == STORAGE_TYPE_SD)
                                   ? "media_player/icon_sd"
                                   : "media_player/icon_usb";
                (void)icon;
                image_create(bar, 30, by, 40, 40);

                widget_t* dbtn = button_create(bar, 10, by, DEV_BAR_W - 20, bh);
                widget_set_text_utf8(dbtn, lb);
                widget_set_prop_int(dbtn, "dev_index", di);
                widget_set_style_str(dbtn, "font_size", "18");
                widget_on(dbtn, EVT_CLICK, on_device_btn_click, NULL);

                const music_app_state_t* st = music_app_get_state();
                widget_set_style_str(dbtn, "text_color",
                    (di == st->current_device_idx) ? COLOR_CYAN : COLOR_GRAY);
                by += bh + bg;
            }
            widget_invalidate_force(bar, NULL);
        }
        break;
    }

    case APP_EVENT_STORAGE_UNMOUNTED: {
        widget_t* lbl = find(W_LBL_STATUS);
        if (lbl) widget_set_text_utf8(lbl, "Removed");
        show_play_view(false);  /* 回到列表界面 */
        s_page_offset = 0;     /* 重置分页 */
        /* 清空 cover_flow */
        if (s_cover_flow) cover_flow_set_items(s_cover_flow, NULL, 0);
        rebuild_playlist_view();
        break;
    }

    case APP_EVENT_SCAN_STARTED: {
        printf(">>>>>>>>>> [SCAN] STARTED event received <<<<<<<<<<\n");
        widget_t* lbl = find(W_LBL_STATUS);
        if (lbl) widget_set_text_utf8(lbl, "Scanning...");
        break;
    }

    case APP_EVENT_SCAN_PROGRESS: {
        /*================================================================
         * Issue #64: Maestro onProgress(count, title) pattern
         *
         * 对标 Maestro importFolderFromTreeUri():
         *   if (importedCount % 20 == 0) onProgress(importedCount, title)
         *   → ViewModel 里只更新一个 progress 数字
         *   → UI 只显示 "Importing... 397 songs"
         *   → 不碰列表, 不碰 adapter, 不碰 cover art
         *
         * 对标 Auxio emitIndexingProgress(progress):
         *   → IndexingState.Indexing(progress)
         *   → HomeFragment 只更新 ProgressBar
         *   → 不碰 RecyclerView 任何 adapter
         *
         * 我们: 只更新 count label + status label, 零 widget 销毁/创建
         *===============================================================*/
        int count = music_app_get_playlist_count();
        widget_t* lbl = find(W_LBL_COUNT);
        if (lbl) {
            char b[64];
            snprintf(b, sizeof(b), "Scanning... %d", count);
            widget_set_text_utf8(lbl, b);
        }
        widget_t* status = find(W_LBL_STATUS);
        if (status) widget_set_text_utf8(status, "Scanning...");
        break;
    }

    case APP_EVENT_SCAN_FINISHED: {
        /*================================================================
         * Issue #64: Maestro flushBatch() + Room Flow 一次性交付 pattern
         *
         * 对标 Maestro: flushBatch() 最后一次 → Room Flow emit →
         *   LazyColumn recompose → 完整列表渲染
         *
         * 对标 Auxio: emitLibrary(result.library) → onLibraryChanged()
         *   → UI 一次性构建完整列表
         *
         * 我们: SCAN_FINISHED 后发 PLAYLIST_CHANGED
         *   → rebuild_playlist_view() 一次
         *   → cover_flow 全量构建一次
         *   → 结束. 而不是之前的125次.
         *===============================================================*/
        int count = music_app_get_playlist_count();
        printf(">>>>>>>>>> [SCAN] FINISHED event received, count=%d <<<<<<<<<<\n", count);
        widget_t* lbl = find(W_LBL_STATUS);
        if (lbl) {
            char b[128];
            snprintf(b, sizeof(b), "%d tracks", count);
            widget_set_text_utf8(lbl, b);
        }
        /* Fall through to PLAYLIST_CHANGED — 一次性重建列表+cover_flow
         * (对标 Auxio emitLibrary → onLibraryChanged → UI构建完整列表) */
    }
    /* fall through */

    case APP_EVENT_PLAYLIST_CHANGED: {
        const music_app_state_t* st = music_app_get_state();
        if (st->playlist_type == PLAYLIST_TYPE_DEVICE || s_active_tab == TAB_ALL)
            rebuild_playlist_view();
        int total = music_app_get_playlist_count();
        int cur = music_app_get_current_index();
        widget_t* lbl = find(W_LBL_COUNT);
        if (lbl) {
            char b[64];
            if (cur >= 0 && total > 0) snprintf(b, sizeof(b), "%d/%d", cur+1, total);
            else snprintf(b, sizeof(b), "%d tracks", total);
            widget_set_text_utf8(lbl, b);
        }

        /* Rebuild cover_flow items from playlist
         *
         * Issue #64 phase_2: 对标 Glide/Coil 异步封面加载
         *
         * Glide pattern (RetroMusicPlayer AlbumCoverPagerAdapter):
         *   getItem(pos) → Fragment创建 → Glide.load(model).into(target)
         *   封面在后台线程解码, 主线程只拿到最终 bitmap
         *
         * 我们的映射:
         *   Step 1: set_items 只填 title/artist (主线程, 快)
         *           → cover_flow 立即渲染 placeholder (首字母)
         *   Step 2: async_extract_art_range() 启动 worker threads
         *           → 后台 fopen+fread ID3 APIC → 写 /tmp/cf_art_N.jpg
         *   Step 3: idle_queue → cover_flow_set_item_cover() (主线程)
         *           → 单个item重绘, 封面渐次出现
         */
        /*
         * 对标 RetroMusicPlayer:
         *   onQueueChanged()         → updateData(newDataSet) 重建carousel
         *   onPlayingMetaChanged()   → setCurrentItem(position) 只滚动
         *
         * 我们: total变了(扫描完成/设备切换/文件夹播放) → 重建cover_flow
         *       total没变(用户点播同一列表里的歌)     → 只滚动, 保留已有封面
         */
        if (s_cover_flow && total > 0) {
            int old_count = cover_flow_get_item_count(s_cover_flow);
            if (old_count != total) {
                /* Queue changed → full rebuild (like onQueueChanged) */
                cover_flow_item_t* cf_items = (cover_flow_item_t*)calloc(
                    total, sizeof(cover_flow_item_t));
                if (cf_items) {
                    int i;
                    for (i = 0; i < total; i++) {
                        const MusicInfo* info = music_app_get_track_info(i);
                        if (info) {
                            char tbuf[MUSIC_MAX_TAG_LEN];
                            const char* t = safe_title(info, tbuf, sizeof(tbuf));
                            strncpy(cf_items[i].title, t, CF_MAX_TITLE - 1);
                            strncpy(cf_items[i].subtitle,
                                    safe_field(info->artist), CF_MAX_SUBTITLE - 1);
                            cf_items[i].uid = i;
                        }
                    }
                    cover_flow_set_items(s_cover_flow, cf_items, total);
                    free(cf_items);

                    /* Load covers for visible range */
                    int center = cur >= 0 ? cur : 0;
                    int vis_lo = center - CF_VISIBLE_RADIUS;
                    int vis_hi = center + CF_VISIBLE_RADIUS;
                    if (vis_lo < 0) vis_lo = 0;
                    if (vis_hi >= total) vis_hi = total - 1;
                    async_extract_art_range(vis_lo, vis_hi, total);
                }
            }
            /* Always scroll to current track (like onPlayingMetaChanged) */
            if (cur >= 0) cover_flow_set_selected(s_cover_flow, cur);
        }
        break;
    }

    case APP_EVENT_TRACK_CHANGED: {
        const music_app_state_t* st = music_app_get_state();
        if (st->current_info) {
            char tbuf[MUSIC_MAX_TAG_LEN];
            const char* title = safe_title(st->current_info, tbuf, sizeof(tbuf));
            widget_t* t = find(W_TITLE);
            if (t) widget_set_text_utf8(t, title);
            widget_t* a = find(W_ARTIST);
            if (a) widget_set_text_utf8(a, safe_field(st->current_info->artist));
            widget_t* al = find(W_ALBUM);
            if (al) widget_set_text_utf8(al, safe_field(st->current_info->album));
        }

        /* Sync cover_flow to current track + load art for visible range */
        {
            int cur = music_app_get_current_index();
            if (s_cover_flow && cur >= 0) {
                cover_flow_set_selected(s_cover_flow, cur);
                /* Trigger art loading around new position — set_selected is
                 * programmatic (no settle callback), so we kick it here. */
                int total = music_app_get_playlist_count();
                if (total > 0) {
                    int lo = cur - CF_VISIBLE_RADIUS;
                    int hi = cur + CF_VISIBLE_RADIUS;
                    if (lo < 0) lo = 0;
                    if (hi >= total) hi = total - 1;
                    async_extract_art_range(lo, hi, total);
                }
            }
        }

        /* Index/total count */
        {
            int cur = music_app_get_current_index();
            int total = music_app_get_playlist_count();
            widget_t* lbl = find(W_LBL_COUNT);
            if (lbl && total > 0) {
                char b[64]; snprintf(b, sizeof(b), "%d/%d", cur+1, total);
                widget_set_text_utf8(lbl, b);
            }
        }

        update_fav_button();
        /* Issue #20: lightweight highlight */
        { int cur = music_app_get_current_index(); update_playlist_highlight(cur); }

        /* Don't auto-switch to play view — respect user's view choice.
         * User can tap a song or tap the playing bar to enter play view. */
        break;
    }

    case APP_EVENT_FAVORITE_CHANGED:
        update_fav_button();
        break;

    case APP_EVENT_STATE_CHANGED: {
        widget_t* btn = find(W_BTN_PLAY);
        if (btn) {
            PlayerState ps = (PlayerState)ip;
            /* F133: play selected=true shows pause icon, false shows play icon */
            widget_set_text_utf8(btn, (ps == PLAYER_STATE_PLAYING) ? "⏸" : "▶");
        }
        break;
    }

    case APP_EVENT_POSITION_CHANGED: {
        if (s_slider_dragging) break;
        const music_app_state_t* st = music_app_get_state();
        int pos = st->current_position_ms, dur = st->current_duration_ms;

        widget_t* sl = find(W_SLIDER);
        if (sl && dur > 0) { slider_set_max(sl, dur); slider_set_value(sl, pos); }

        char buf[16];
        widget_t* lc = find(W_TIME_CUR);
        if (lc) { format_time(buf, sizeof(buf), pos); widget_set_text_utf8(lc, buf); }
        widget_t* lt = find(W_TIME_TOTAL);
        if (lt && dur > 0) { format_time(buf, sizeof(buf), dur); widget_set_text_utf8(lt, buf); }

        /* Scrolling lyrics view */
        {
            if (s_lyrics) {
                const lrc_data_t* lrc = music_app_get_lyrics();
                if (lrc && lrc->count > 0) {
                    if (s_lyrics->lrc != lrc) {
                        lyrics_view_set_data(s_lyrics, lrc);
                    }
                    lyrics_view_seek(s_lyrics, pos);
                } else {
                    lyrics_view_reset(s_lyrics);
                }
            }
        }
        break;
    }

    case APP_EVENT_ERROR: {
        widget_t* lbl = find(W_LBL_STATUS);
        if (lbl) widget_set_text_utf8(lbl, "Error");
        break;
    }

    default: break;
    }
}