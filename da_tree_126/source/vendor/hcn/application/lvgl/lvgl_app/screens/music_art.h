#ifndef MUSIC_ART_H
#define MUSIC_ART_H

#include <stdbool.h>
#include <stdint.h>
#include "lvgl/lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    lv_image_dsc_t dsc;
    uint8_t *pixels;
} music_art_img_t;

#define MUSIC_ART_CACHE_MAX 24

music_art_img_t *music_art_decode(const uint8_t *data, int size, int px, int radius);
music_art_img_t *music_art_make_placeholder(int px, int radius, uint32_t bg_rgb, uint32_t disc_rgb);
music_art_img_t *music_art_make_backdrop(const music_art_img_t *src, int w, int h);
void music_art_free(music_art_img_t *img);

void music_art_init(void);
void music_art_deinit(void);

typedef void (*music_art_ready_cb)(const char *path, void *user);
void music_art_set_ready_cb(music_art_ready_cb cb, void *user);
typedef void (*music_art_evict_cb)(const music_art_img_t *img, void *user);
void music_art_set_evict_cb(music_art_evict_cb cb, void *user);

const music_art_img_t *music_art_get(const char *path, int px, int radius, bool *known);

#ifdef __cplusplus
}
#endif
#endif
