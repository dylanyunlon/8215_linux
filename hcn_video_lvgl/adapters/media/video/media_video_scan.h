#ifndef MEDIA_VIDEO_SCAN_H
#define MEDIA_VIDEO_SCAN_H

#include "media_video.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MV_SCAN_MAX_ITEMS 4096
#define MV_SCAN_MAX_DEPTH 8

typedef struct {
    media_video_item_t *items;
    int count;
    int capacity;
} mv_list_t;

typedef struct {
    const char *ext;
    const char *container;
    const char *codecs;
} mv_format_t;

const mv_format_t *mv_formats(int *count);
bool mv_is_video_file(const char *name);

void mv_list_init(mv_list_t *list);
void mv_list_free(mv_list_t *list);
int mv_list_append(mv_list_t *list, const media_video_item_t *item);
void mv_list_sort(mv_list_t *list);
int mv_list_folders(const mv_list_t *list, int first, char (*names)[MEDIA_VIDEO_NAME_MAX], int capacity);
int mv_natural_compare(const char *a, const char *b);

int mv_scan_directory(mv_list_t *list, const char *root, const volatile int *cancel);
bool mv_path_under(const char *path, const char *dir);

#ifdef __cplusplus
}
#endif

#endif
