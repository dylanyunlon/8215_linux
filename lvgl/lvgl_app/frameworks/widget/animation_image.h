/**
 * @file animation_image.h
 * @brief Reusable frame-sequence animation control.
 */

#ifndef ANIMATION_IMAGE_H
#define ANIMATION_IMAGE_H

#include "lvgl.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 序列帧配置；target 可直接指定控件，否则通过 page/bind 解析目标。 */
typedef struct {
    const char *page;            /* Layout page name used with bind. */
    const char *bind;            /* Optional semantic binding key. */
    lv_obj_t *target;            /* Optional direct target object. */
    const char *resource;        /* Optional prefix: <resource>_<state>. */
    const char *state;           /* State token or image-relative state path. */
    const char *animation_theme; /* Optional animation group directory. */
    uint32_t fps;                /* 0 uses the default. */
    uint32_t max_frames;         /* 0 uses the default. */
} animation_image_config_t;

typedef struct animation_image animation_image_t;

/*
 * Frames are loaded from:
 *   <assets>/image/<resource>_<state>/<animation_theme>/000.png
 * If resource is empty, state is treated as the complete image-relative path.
 * If animation_theme is empty, no extra directory is appended.
 */
/*
 * 所有接口由 UI 线程调用；创建后由调用方 destroy，动画结束不会自动释放对象。
 */
animation_image_t *animation_image_create(const animation_image_config_t *config);
/** 停止计时器并释放动画及帧对象；调用后 anim 失效，不能再次使用。 */
void animation_image_destroy(animation_image_t *anim);

/** 替换借用的目标控件并重建帧对象；不接管目标所有权，返回 0 或 -1。 */
int animation_image_set_target(animation_image_t *anim, lv_obj_t *target);
/** 复制状态名并重新加载帧；失败恢复原状态，返回 -1；成功 0。 */
int animation_image_set_state(animation_image_t *anim, const char *state);
/** 复制动画组目录并重新加载帧；失败恢复原组，返回 -1；成功 0。 */
int animation_image_set_animation_theme(animation_image_t *anim, const char *animation_theme);
/** 按当前配置重新枚举并加载帧；成功 0，路径或帧资源无效 -1。 */
int animation_image_reload(animation_image_t *anim);

/** 恢复计时器并显示当前帧；无帧或句柄无效返回 -1，成功 0。 */
int animation_image_play(animation_image_t *anim);
/** 暂停计时器并保留当前帧与播放位置。 */
void animation_image_pause(animation_image_t *anim);

/** 查询是否处于播放状态；NULL 返回 false。 */
bool animation_image_is_playing(const animation_image_t *anim);
/** 查询已加载帧数；NULL 返回 0。 */
uint16_t animation_image_frame_count(const animation_image_t *anim);
/** 查询当前零基帧索引；NULL 返回 0。 */
uint16_t animation_image_frame_index(const animation_image_t *anim);

#ifdef __cplusplus
}
#endif

#endif /* ANIMATION_IMAGE_H */
