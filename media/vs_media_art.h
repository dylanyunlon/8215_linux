#ifndef VS_MEDIA_ART_H
#define VS_MEDIA_ART_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 引用计数封面对象；由服务后端持有，调用方只能 acquire/release。 */
typedef struct vs_media_art vs_media_art_t;
/** 借用的 ARGB8888 像素视图，字节顺序沿用运行平台；引用释放后失效。 */
typedef struct {
    const uint8_t *pixels; /**< 不可修改或释放，长度为 width * height * 4 字节。 */
    unsigned width;        /**< 像素宽度。 */
    unsigned height;       /**< 像素高度。 */
} vs_media_art_pixels_t;

/*
 * 封面与模糊背景共用单个异步解码缓存：请求不会阻塞等待解码。
 * 切曲期间应先检查 pending；尚未完成时保留旧图，完成但 acquire 返回 NULL 才使用默认图。
 */
void vs_media_art_request(const char *path);
/*
 * 复制压缩图片数据到内部队列，调用返回后调用方可释放 data。
 * 相同 key 的已启动请求直接返回 0；新 key 必须有有效数据。
 * 未装配返回 -ENODEV，参数非法 -EINVAL，其余失败透传 adapter 返回值。
 */
int vs_media_art_request_data(const char *key, const uint8_t *data, size_t size);
/** 请求指定蓝牙封面版本的异步解码；0 已接收，未连接/无数据为负错误。 */
int vs_bt_music_art_request(unsigned revision);
/** 查询指定键是否仍在异步处理；NULL/未装配返回 false。 */
bool vs_media_art_pending(const char *path);
/*
 * 成功返回一个持有引用的对象，使用完必须 release。
 * cover/background 返回借用的像素指针，只能在该引用存活期间使用，调用方不可释放像素。
 */
vs_media_art_t *vs_media_art_acquire(const char *path);
/** 释放 acquire 得到的一次引用；NULL 无操作，必须在服务销毁前调用。 */
void vs_media_art_release(vs_media_art_t *art);
/** 借用当前封面像素；NULL 返回空视图。 */
vs_media_art_pixels_t vs_media_art_cover(const vs_media_art_t *art);
/** 借用已生成的模糊背景像素，不在绘制帧中重复计算模糊。 */
vs_media_art_pixels_t vs_media_art_background(const vs_media_art_t *art);
/** 返回日/夜背景遮罩不透明度，范围 0..255；NULL 返回 0。 */
uint8_t vs_media_art_background_tint(const vs_media_art_t *art, bool day);

#ifdef __cplusplus
}
#endif
#endif
