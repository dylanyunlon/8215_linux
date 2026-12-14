#ifndef MUSIC_ART_VIEWMODEL_H
#define MUSIC_ART_VIEWMODEL_H
#include <stdbool.h>
#include <stdint.h>

/** 只读封面引用，内部由服务缓存持有；每次取得后必须 release，像素借用至释放。 */
typedef struct music_art_frame music_art_frame_t;
/** 与绘图库无关的 ARGB8888 像素视图，不拥有 pixels。 */
typedef struct {
    const uint8_t *pixels;
    unsigned width;
    unsigned height;
} music_art_pixels_t;
/** 页面独占的请求状态，零初始化；仅消费线程访问，不持有控件或定时器。 */
typedef struct {
    unsigned revision;
    uint64_t wait_started_ms;
    bool revision_valid;
} music_art_viewmodel_t;

/** 请求本地封面；true 时 out 接收一份引用或 NULL（确认无封面），false 保留旧图。
 * out 非空，false 时不修改；异步完成由媒体事件驱动重试，无周期读取。 */
bool music_art_viewmodel_local(const char *path, music_art_frame_t **out);
/** 蓝牙请求/版本及缺图宽限由 VM 控制；true 时 out 含引用或 NULL。
 * false 时保留旧图；retry_ms>0 表示需要一次性到期重试，0 表示等待服务完成事件。
 * vm/out/retry_ms 非空，断连清理请求状态并返回 NULL，不访问 LVGL。 */
bool music_art_viewmodel_bluetooth(music_art_viewmodel_t *vm, bool connected,
                                   unsigned revision, music_art_frame_t **out, uint32_t *retry_ms);
/** 释放一次查询引用；NULL 无操作。绘制/纹理引用必须先解除。 */
void music_art_frame_release(music_art_frame_t *frame);
/** 返回借用像素，不解码、不计算模糊，frame 为 NULL 时返回空视图。 */
music_art_pixels_t music_art_frame_cover(const music_art_frame_t *frame);
music_art_pixels_t music_art_frame_background(const music_art_frame_t *frame);
/** 日/夜遮罩不透明度 0..255，NULL 返回 0；只读服务已计算的结果。 */
uint8_t music_art_frame_tint(const music_art_frame_t *frame, bool day);
#endif
