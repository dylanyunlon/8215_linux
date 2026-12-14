#ifdef HCN_APP_HAVE_MUSIC
#ifndef UI_LAYOUT_MUSIC_ART_H
#define UI_LAYOUT_MUSIC_ART_H
#include "ui_layout_page.h"
#include "mvvm/viewmodel/music_art_viewmodel.h"
/*
 * 由页面持有并零初始化，在 UI 线程更新。销毁页面/布局前必须 clear，
 * 以先撤销动画、解除 widget 图片引用，再释放仍被 LVGL/GL 使用的封面内存。
 */
typedef struct {
    music_art_frame_t *art;
    lv_image_dsc_t cover;
    lv_image_dsc_t background;
    ui_layout_t *layout;
    const char *cover_bind;
    const char *background_bind;
    uint32_t background_fade_ms;
    music_art_frame_t *previous_art;
    music_art_frame_t *pending_art; /**< 过渡期间最新到达的封面引用，结束后消费；clear 释放。 */
    lv_image_dsc_t previous_background;
    lv_obj_t *background_overlay;
    bool background_refresh_active;
#ifdef HCN_APP_HAVE_BT
    lv_timer_t *bluetooth_wait_timer; /**< 缺封面时仅创建一次1500ms截止任务，非周期刷新。 */
    music_art_viewmodel_t request; /**< 请求版本和缺图宽限由 VM 管理。 */
#endif
} ui_layout_music_art_t;
void ui_layout_music_art_update(ui_layout_music_art_t *view, const char *path);
void ui_layout_music_art_clear(ui_layout_music_art_t *view);
#ifdef HCN_APP_HAVE_BT
void ui_layout_music_art_update_bluetooth(ui_layout_music_art_t *view, bool connected,
                                          unsigned revision);
#endif
#endif

#endif
