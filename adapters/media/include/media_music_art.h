#ifndef MEDIA_MUSIC_ART_H
#define MEDIA_MUSIC_ART_H

#include <media/vs_media_art.h>

/*
 * 封面与模糊背景共用单个异步解码缓存：请求不会阻塞等待解码。
 * 切曲期间应先检查 pending；尚未完成时保留旧图，完成但 acquire 返回 NULL 才使用默认图。
 */
void media_music_art_request(const char *path);
/*
 * 复制压缩图片数据到内部队列，调用返回后调用方可释放 data。
 * 相同 key 的已启动请求直接返回 0；新 key 必须有有效数据，失败返回 -1。
 */
int media_music_art_request_data(const char *key, const uint8_t *data, size_t size);
bool media_music_art_pending(const char *path);
/*
 * 成功返回一个持有引用的对象，使用完必须 release。
 * cover/background 返回借用的像素指针，只能在该引用存活期间使用，调用方不可释放像素。
 */
vs_media_art_t *media_music_art_acquire(const char *path);
void media_music_art_release(vs_media_art_t *art);
vs_media_art_pixels_t media_music_art_cover(const vs_media_art_t *art);
vs_media_art_pixels_t media_music_art_background(const vs_media_art_t *art);
uint8_t media_music_art_background_tint(const vs_media_art_t *art, bool day);
void media_music_art_deinit(void);
#endif
