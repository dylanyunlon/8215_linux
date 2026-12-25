#include <errno.h>
#include <pthread.h>
#include <string.h>

#include "../media_video_core.h"

static pthread_mutex_t api_lock = PTHREAD_MUTEX_INITIALIZER;
static mv_ctx_t *ctx;
static media_video_platform_t platform;
static bool platform_set;

#define WITH_CTX(call)                              \
    do {                                            \
        mv_ctx_t *c = ctx;                          \
        if (!c) return -ENODEV;                     \
        return call;                                \
    } while (0)

int media_video_init(void)
{
    media_video_engine_t engine;
    mv_ctx_t *c;
    pthread_mutex_lock(&api_lock);
    if (ctx) {
        pthread_mutex_unlock(&api_lock);
        return 0;
    }
    if (media_video_engine_load(&engine) != 0) {
        pthread_mutex_unlock(&api_lock);
        return -ENOTSUP;
    }
    c = mv_ctx_create(&engine, platform_set ? &platform : NULL);
    if (!c) {
        pthread_mutex_unlock(&api_lock);
        return -ENOTSUP;
    }
    ctx = c;
    pthread_mutex_unlock(&api_lock);
    return 0;
}

void media_video_deinit(void)
{
    mv_ctx_t *c;
    pthread_mutex_lock(&api_lock);
    c = ctx;
    ctx = NULL;
    pthread_mutex_unlock(&api_lock);
    mv_ctx_destroy(c);
}

void media_video_poll(void)
{
    mv_ctx_t *c = ctx;
    if (c) mv_ctx_poll(c);
}

void media_video_set_platform(const media_video_platform_t *p)
{
    pthread_mutex_lock(&api_lock);
    memset(&platform, 0, sizeof(platform));
    platform_set = p != NULL;
    if (p) platform = *p;
    if (ctx) mv_ctx_set_platform(ctx, p);
    pthread_mutex_unlock(&api_lock);
}

int media_video_set_frame_sink(media_video_frame_fn fn, void *user, int pix_fmt, int max_width, int max_height)
{
    WITH_CTX(mv_ctx_set_frame_sink(c, fn, user, pix_fmt, max_width, max_height));
}

int media_video_set_window(int x, int y, int w, int h) { WITH_CTX(mv_ctx_set_window(c, x, y, w, h)); }
int media_video_set_audio_device(const char *device) { WITH_CTX(mv_ctx_set_audio_device(c, device)); }
int media_video_set_scan_root(const char *path) { WITH_CTX(mv_ctx_set_scan_root(c, path)); }

void media_video_set_driving_watch(bool enabled)
{
    mv_ctx_t *c = ctx;
    if (c) mv_ctx_set_driving_watch(c, enabled);
}

int media_video_select(bool active)
{
    if (!ctx && !active) return 0;
    if (!ctx) {
        int rc = media_video_init();
        if (rc != 0) return rc;
    }
    WITH_CTX(mv_ctx_select(c, active));
}

int media_video_rescan(void) { WITH_CTX(mv_ctx_rescan(c)); }

int media_video_get_items(int first, media_video_item_t *items, int capacity, uint32_t *revision)
{
    WITH_CTX(mv_ctx_get_items(c, first, items, capacity, revision));
}

int media_video_get_folders(int first, char (*names)[MEDIA_VIDEO_NAME_MAX], int capacity, uint32_t *revision)
{
    WITH_CTX(mv_ctx_get_folders(c, first, names, capacity, revision));
}

int media_video_play_index(int index, uint32_t revision) { WITH_CTX(mv_ctx_play_index(c, index, revision)); }
int media_video_play_path(const char *path) { WITH_CTX(mv_ctx_play_path(c, path)); }
int media_video_play(void) { WITH_CTX(mv_ctx_play(c)); }
int media_video_play_pause(void) { WITH_CTX(mv_ctx_play_pause(c)); }
int media_video_pause(void) { WITH_CTX(mv_ctx_pause(c)); }
int media_video_next(void) { WITH_CTX(mv_ctx_next(c)); }
int media_video_previous(void) { WITH_CTX(mv_ctx_previous(c)); }
int media_video_stop(void) { WITH_CTX(mv_ctx_stop(c)); }
int media_video_seek(int position_ms) { WITH_CTX(mv_ctx_seek(c, position_ms)); }
int media_video_set_repeat(media_video_repeat_t repeat) { WITH_CTX(mv_ctx_set_repeat(c, repeat)); }

void media_video_storage_event(bool mounted, const char *mount_point)
{
    mv_ctx_t *c = ctx;
    if (c) mv_ctx_storage_event(c, mounted, mount_point);
}

void media_video_get_snapshot(media_video_snapshot_t *snapshot)
{
    mv_ctx_t *c = ctx;
    if (!snapshot) return;
    if (c) {
        mv_ctx_get_snapshot(c, snapshot);
        return;
    }
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->can_watch = true;
}
