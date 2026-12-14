#include "music_art_viewmodel.h"
#include <media/vs_media_art.h>
#include <events/vs_events.h>
#include <stddef.h>
#include <stdio.h>

/** 不建立第二份缓存；opaque 引用保持服务对象身份，跨 View 共享底层像素。 */
bool music_art_viewmodel_local(const char *path, music_art_frame_t **out)
{
    vs_media_art_t *art = NULL;
    if (path != NULL && path[0] != 0) {
        vs_media_art_request(path);
        art = vs_media_art_acquire(path);
        if (art == NULL) {
            if (vs_media_art_pending(path)) {
                return false;
            }
            art = vs_media_art_acquire(path);
        }
    }
    *out = (music_art_frame_t *)art;
    return true;
}

bool music_art_viewmodel_bluetooth(music_art_viewmodel_t *vm, bool connected,
                                   unsigned revision, music_art_frame_t **out, uint32_t *retry_ms)
{
    *retry_ms = 0;
    if (!connected) {
        vm->revision_valid = false;
        *out = NULL;
        return true;
    }
    uint64_t now = vs_events_now_ms();
    if (!vm->revision_valid || vm->revision != revision) {
        vm->revision = revision;
        vm->wait_started_ms = now;
        vm->revision_valid = true;
    }
    char key[64];
    snprintf(key, sizeof(key), "bt-cover:%u", revision);
    int result = vs_bt_music_art_request(revision);
    vs_media_art_t *art = result == 0 ? vs_media_art_acquire(key) : NULL;
    if (art == NULL && vs_media_art_pending(key)) {
        return false;
    }
    uint64_t elapsed = now - vm->wait_started_ms;
    if (art == NULL && elapsed < 1500) {
        *retry_ms = (uint32_t)(1500 - elapsed);
        return false;
    }
    *out = (music_art_frame_t *)art;
    return true;
}

void music_art_frame_release(music_art_frame_t *frame)
{
    vs_media_art_release((vs_media_art_t *)frame);
}

music_art_pixels_t music_art_frame_cover(const music_art_frame_t *frame)
{
    vs_media_art_pixels_t pixels = vs_media_art_cover((const vs_media_art_t *)frame);
    return (music_art_pixels_t){pixels.pixels, pixels.width, pixels.height};
}

music_art_pixels_t music_art_frame_background(const music_art_frame_t *frame)
{
    vs_media_art_pixels_t pixels = vs_media_art_background((const vs_media_art_t *)frame);
    return (music_art_pixels_t){pixels.pixels, pixels.width, pixels.height};
}

uint8_t music_art_frame_tint(const music_art_frame_t *frame, bool day)
{
    return vs_media_art_background_tint((const vs_media_art_t *)frame, day);
}
