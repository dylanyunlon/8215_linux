#ifdef HCN_APP_HAVE_MUSIC
#include "ui_layout_music_art.h"
#include "hcn_theme.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include <string.h>
#include <stdlib.h>
#if LV_USE_DRAW_OPENGLES
#include "src/draw/opengles/lv_draw_opengles.h"
#endif

static void present_art(ui_layout_music_art_t *view, music_art_frame_t *art);

#ifdef HCN_APP_HAVE_BT
#include <stdio.h>
#include <stdlib.h>

static void bluetooth_wait_done(lv_timer_t *timer)
{
    ui_layout_music_art_t *view = lv_timer_get_user_data(timer);
    view->bluetooth_wait_timer = NULL;
    ui_layout_music_art_update_bluetooth(view, view->request.revision_valid,
                                         view->request.revision);
}

void ui_layout_music_art_update_bluetooth(ui_layout_music_art_t *view, bool connected,
                                          unsigned revision)
{
    music_art_frame_t *art = NULL;
    uint32_t retry_ms = 0;
    if (!music_art_viewmodel_bluetooth(&view->request, connected, revision, &art, &retry_ms)) {
        if (retry_ms != 0 && view->bluetooth_wait_timer == NULL) {
            view->bluetooth_wait_timer = lv_timer_create(bluetooth_wait_done, retry_ms, view);
            if (view->bluetooth_wait_timer != NULL)
                lv_timer_set_repeat_count(view->bluetooth_wait_timer, 1);
        }
        return;
    }
    if (view->bluetooth_wait_timer != NULL) {
        lv_timer_delete(view->bluetooth_wait_timer);
        view->bluetooth_wait_timer = NULL;
    }
    present_art(view, art);
}
#endif

static void descriptor(lv_image_dsc_t *image, music_art_pixels_t pixels)
{
    memset(image, 0, sizeof(*image));
    image->header.magic = LV_IMAGE_HEADER_MAGIC;
    image->header.flags = LV_IMAGE_FLAGS_MODIFIABLE;
    image->header.cf = LV_COLOR_FORMAT_ARGB8888;
    image->header.w = pixels.width;
    image->header.h = pixels.height;
    image->header.stride = pixels.width * 4;
    image->data_size = pixels.width * pixels.height * 4;
    image->data = pixels.pixels;
}
static unsigned background_refresh_users;

static void background_fade_step(void *context, int32_t value)
{
    ui_layout_music_art_t *view = context;
    if (view->background_overlay != NULL)
        lv_obj_set_style_opa(view->background_overlay, (lv_opa_t)value, 0);
}

/*
 * 先停止动画并删除覆盖层，再解除 GL/图片缓存引用，最后释放旧封面。
 * 顺序不能颠倒：绘制缓存可能仍引用 previous_background 指向的像素。
 */
static void background_fade_release(ui_layout_music_art_t *view)
{
    lv_anim_delete(view, background_fade_step);
    if (view->background_overlay != NULL) {
        lv_obj_delete(view->background_overlay);
        view->background_overlay = NULL;
#if LV_USE_DRAW_OPENGLES
        lv_draw_opengles_release_image(&view->previous_background);
#endif
        lv_image_cache_drop(&view->previous_background);
        music_art_frame_release(view->previous_art);
        view->previous_art = NULL;
        if (view->background_refresh_active && background_refresh_users != 0 &&
            --background_refresh_users == 0 && !hcn_theme_is_transitioning()) {
            lv_timer_t *timer = lv_display_get_refr_timer(lv_display_get_default());
            if (timer != NULL)
                lv_timer_set_period(timer, LV_DEF_REFR_PERIOD);
        }
        view->background_refresh_active = false;
    }
}

static void background_fade_done(lv_anim_t *animation)
{
    ui_layout_music_art_t *view = animation->var;
    background_fade_release(view);
    music_art_frame_t *pending = view->pending_art;
    view->pending_art = NULL;
    if (pending != NULL)
        present_art(view, pending);
}

void ui_layout_music_art_clear(ui_layout_music_art_t *view)
{
#ifdef HCN_APP_HAVE_BT
    if (view->bluetooth_wait_timer != NULL) {
        lv_timer_delete(view->bluetooth_wait_timer);
        view->bluetooth_wait_timer = NULL;
    }
#endif
    music_art_frame_release(view->pending_art);
    view->pending_art = NULL;
    background_fade_release(view);
    if (view->art == NULL)
        return;
    if (view->layout != NULL) {
        (void)ui_layout_set_image_data(view->layout, view->cover_bind, NULL);
        lv_obj_t *cover = ui_layout_bind_widget(view->layout, view->cover_bind);
        if (cover != NULL) {
            lv_image_set_inner_align(cover, LV_IMAGE_ALIGN_STRETCH);
            lv_image_set_pivot(cover, 0, 0);
        }
        if (view->background_bind != NULL) {
            (void)ui_layout_set_image_data(view->layout, view->background_bind, NULL);
            lv_obj_t *background = ui_layout_bind_widget(view->layout, view->background_bind);
            if (background != NULL) {
                lv_image_set_scale(background, 256);
                lv_obj_set_style_image_recolor_opa(background, LV_OPA_TRANSP, 0);
            }
        }
    }
#if LV_USE_DRAW_OPENGLES
    lv_draw_opengles_release_image(&view->background);
#endif
    lv_image_cache_drop(&view->cover);
    lv_image_cache_drop(&view->background);
    music_art_frame_release(view->art);
    view->art = NULL;
}
/*
 * 新曲解码未完成时继续显示旧图；确认任务结束且无封面后才恢复默认资源。
 */
void ui_layout_music_art_update(ui_layout_music_art_t *view, const char *path)
{
#ifdef HCN_APP_HAVE_BT
    if (view->bluetooth_wait_timer != NULL) {
        lv_timer_delete(view->bluetooth_wait_timer);
        view->bluetooth_wait_timer = NULL;
    }
#endif
    music_art_frame_t *art = NULL;
    if (!music_art_viewmodel_local(path, &art))
        return;
    present_art(view, art);
}

/** 主题或染色值变化时才写样式，避免 100ms 轮询反复使全屏背景失效重绘。 */
static void background_tint_update(lv_obj_t *image, lv_color_t color, lv_opa_t opacity)
{
    if (!lv_color_eq(lv_obj_get_style_image_recolor(image, 0), color))
        lv_obj_set_style_image_recolor(image, color, 0);
    if (lv_obj_get_style_image_recolor_opa(image, 0) != opacity)
        lv_obj_set_style_image_recolor_opa(image, opacity, 0);
}

static void present_art(ui_layout_music_art_t *view, music_art_frame_t *art)
{
    lv_obj_t *image = ui_layout_bind_widget(view->layout, view->cover_bind);
    if (image != NULL)
        lv_image_set_inner_align(image, LV_IMAGE_ALIGN_STRETCH);
    if (view->background_bind != NULL) {
        lv_obj_t *background = ui_layout_bind_widget(view->layout, view->background_bind);
        if (background != NULL) {
            bool day = ui_layout_get_theme(view->layout) == UI_LAYOUT_THEME_DAY;
            lv_opa_t opacity =
                art == NULL ? LV_OPA_TRANSP : music_art_frame_tint(view->art, day);
            background_tint_update(background, day ? lv_color_white() : lv_color_black(), opacity);
        }
    }
    if (view->background_overlay != NULL) {
        bool day = ui_layout_get_theme(view->layout) == UI_LAYOUT_THEME_DAY;
        background_tint_update(view->background_overlay, day ? lv_color_white() : lv_color_black(),
                               music_art_frame_tint(view->previous_art, day));
    }
    if (art == view->art) {
        music_art_frame_release(view->pending_art);
        view->pending_art = NULL;
        music_art_frame_release(art);
        return;
    }
    if (view->background_overlay != NULL && art != NULL) {
        music_art_frame_release(view->pending_art);
        view->pending_art = art;
        return;
    }
    music_art_frame_t *previous = NULL;
    lv_obj_t *background_widget = view->background_bind != NULL
                                      ? ui_layout_bind_widget(view->layout, view->background_bind)
                                      : NULL;
    lv_obj_t *overlay = NULL;
    if (art != NULL && view->art != NULL && background_widget != NULL &&
        view->background_fade_ms != 0) {
        overlay = lv_image_create(lv_obj_get_parent(background_widget));
        if (overlay != NULL) {
            previous = view->art;
            view->art = NULL;
        }
    }
    if (previous != NULL) {
#if LV_USE_DRAW_OPENGLES
        lv_draw_opengles_release_image(&view->background);
#endif
        lv_image_cache_drop(&view->cover);
        lv_image_cache_drop(&view->background);
    } else
        ui_layout_music_art_clear(view);
    if (art == NULL)
        return;
    view->art = art;
    view->previous_art = previous;
    view->background_overlay = overlay;
    descriptor(&view->cover, music_art_frame_cover(art));
    (void)ui_layout_set_image_data(view->layout, view->cover_bind, &view->cover);
    lv_obj_t *cover = ui_layout_bind_widget(view->layout, view->cover_bind);
    if (cover != NULL) {
        lv_image_set_inner_align(cover, LV_IMAGE_ALIGN_STRETCH);
        lv_image_set_pivot(cover, 0, 0);
    }
    if (view->background_bind != NULL) {
        descriptor(&view->background, music_art_frame_background(art));
#if LV_USE_DRAW_OPENGLES
        if (view->background_fade_ms != 0)
            (void)lv_draw_opengles_retain_image(&view->background);
#endif
        (void)ui_layout_set_image_data(view->layout, view->background_bind, &view->background);
        lv_obj_t *background = ui_layout_bind_widget(view->layout, view->background_bind);
        if (background != NULL) {
            lv_image_set_inner_align(background, LV_IMAGE_ALIGN_STRETCH);
            lv_image_set_pivot(background, 0, 0);
            bool day = ui_layout_get_theme(view->layout) == UI_LAYOUT_THEME_DAY;
            background_tint_update(background, day ? lv_color_white() : lv_color_black(),
                                   music_art_frame_tint(art, day));
        }
        if (overlay != NULL) {
            descriptor(&view->previous_background, music_art_frame_background(previous));
            lv_image_set_src(overlay, &view->previous_background);
            lv_obj_set_pos(overlay, lv_obj_get_x(background), lv_obj_get_y(background));
            lv_obj_set_size(overlay, lv_obj_get_width(background), lv_obj_get_height(background));
            lv_obj_move_to_index(overlay, lv_obj_get_index(background) + 1);
            lv_image_set_inner_align(overlay, LV_IMAGE_ALIGN_STRETCH);
            lv_image_set_pivot(overlay, 0, 0);
            lv_obj_remove_flag(overlay, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_remove_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
            background_tint_update(
                overlay, lv_obj_get_style_image_recolor(background, 0),
                music_art_frame_tint(previous, ui_layout_get_theme(view->layout) ==
                                                           UI_LAYOUT_THEME_DAY));
#if LV_USE_DRAW_OPENGLES
            if (!lv_draw_opengles_retain_image(&view->previous_background)) {
                background_fade_release(view);
                return;
            }
#endif
            view->background_refresh_active = true;
            if (background_refresh_users++ == 0) {
                lv_timer_t *timer = lv_display_get_refr_timer(lv_display_get_default());
                if (timer != NULL)
                    lv_timer_set_period(timer, 16);
            }
            lv_anim_t animation;
            lv_anim_init(&animation);
            lv_anim_set_var(&animation, view);
            lv_anim_set_values(&animation, LV_OPA_COVER, LV_OPA_TRANSP);
            lv_anim_set_duration(&animation, view->background_fade_ms);
            lv_anim_set_exec_cb(&animation, background_fade_step);
            lv_anim_set_path_cb(&animation, lv_anim_path_linear);
            lv_anim_set_completed_cb(&animation, background_fade_done);
            if (lv_anim_start(&animation) == NULL)
                background_fade_release(view);
        }
    }
}

#endif
