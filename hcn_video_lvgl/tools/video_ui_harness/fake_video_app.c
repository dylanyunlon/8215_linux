#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fake_video_app.h"
#include "media_video.h"

static media_video_item_t *items;
static int item_count;
static media_video_snapshot_t snap;
static media_video_frame_fn sink_fn;
static void *sink_user;
static fake_video_counters_t cnt;

fake_video_counters_t *fake_video(void) { return &cnt; }

void fake_video_reset(void)
{
    free(items);
    items = NULL;
    item_count = 0;
    memset(&snap, 0, sizeof(snap));
    memset(&cnt, 0, sizeof(cnt));
    snap.can_watch = true;
    snap.revision = 1;
    snap.index = -1;
    snap.repeat = MEDIA_VIDEO_REPEAT_QUEUE;
    sink_fn = NULL;
}

void fake_video_set_items(int n, int per_folder)
{
    free(items);
    items = (media_video_item_t *)calloc((size_t)(n ? n : 1), sizeof(*items));
    item_count = n;
    for (int i = 0; i < n; i++) {
        int f = i / per_folder;
        snprintf(items[i].folder, sizeof(items[i].folder), "文件夹%d", f + 1);
        snprintf(items[i].title, sizeof(items[i].title), "电影 %d 第一季", i + 1);
        snprintf(items[i].path, sizeof(items[i].path), "/media/sd/f%d/v%d.mp4", f, i);
        items[i].size = (int64_t)(100 + i) * 1024 * 1024;
    }
    snap.count = n;
    snap.revision++;
}

media_video_snapshot_t *fake_video_snap(void) { return &snap; }

void fake_video_push_frame(int w, int h)
{
    static uint16_t px[1024 * 600];
    if (!sink_fn) return;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int r = x * 31 / w;
            int g = y * 63 / h;
            int b = 20;
            px[y * w + x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    sink_fn((const uint8_t *)px, w, h, w * 2, 1, 0, sink_user);
}

int media_video_init(void) { return 0; }
void media_video_deinit(void) {}
void media_video_poll(void) { cnt.poll++; }
void media_video_set_platform(const media_video_platform_t *p) { (void)p; }

int media_video_set_frame_sink(media_video_frame_fn fn, void *user, int pix_fmt, int mw, int mh)
{
    (void)pix_fmt;
    (void)mw;
    (void)mh;
    sink_fn = fn;
    sink_user = user;
    cnt.sink_calls++;
    return 0;
}

int media_video_set_window(int x, int y, int w, int h)
{
    cnt.window[0] = x;
    cnt.window[1] = y;
    cnt.window[2] = w;
    cnt.window[3] = h;
    return 0;
}

int media_video_set_audio_device(const char *d) { (void)d; return 0; }
int media_video_set_scan_root(const char *p) { snprintf(cnt.scan_root, sizeof(cnt.scan_root), "%s", p); return 0; }
void media_video_set_driving_watch(bool e) { (void)e; }

int media_video_select(bool active)
{
    cnt.select_calls++;
    cnt.selected = active;
    return cnt.select_rc;
}

int media_video_rescan(void) { cnt.rescans++; return 0; }

int media_video_get_items(int first, media_video_item_t *out, int capacity, uint32_t *revision)
{
    int n = item_count - first;
    if (revision) *revision = snap.revision;
    if (n < 0) n = 0;
    if (n > capacity) n = capacity;
    if (n > 0) memcpy(out, items + first, (size_t)n * sizeof(*out));
    cnt.get_items_calls++;
    return n;
}

int media_video_get_folders(int first, char (*names)[MEDIA_VIDEO_NAME_MAX], int capacity, uint32_t *revision)
{
    (void)first; (void)names; (void)capacity; (void)revision;
    return 0;
}

int media_video_play_index(int index, uint32_t revision)
{
    cnt.play_index_calls++;
    cnt.last_play_index = index;
    cnt.last_play_revision = (int)revision;
    if (!snap.can_watch) return -EACCES;
    if (revision != snap.revision) return -EAGAIN;
    if (index < 0 || index >= item_count) return -ENOENT;
    snap.index = index;
    snap.state = MEDIA_VIDEO_STATE_PLAYING;
    snprintf(snap.title, sizeof(snap.title), "%s", items[index].title);
    snprintf(snap.path, sizeof(snap.path), "%s", items[index].path);
    snap.duration_ms = 3725000;
    snap.position_ms = 0;
    snap.backend = cnt.backend ? cnt.backend : 2;
    return 0;
}

int media_video_play_path(const char *p) { (void)p; return 0; }
int media_video_play(void) { cnt.play_calls++; snap.state = MEDIA_VIDEO_STATE_PLAYING; return 0; }

int media_video_play_pause(void)
{
    cnt.play_pause_calls++;
    snap.state = snap.state == MEDIA_VIDEO_STATE_PLAYING ? MEDIA_VIDEO_STATE_PAUSED : MEDIA_VIDEO_STATE_PLAYING;
    return 0;
}

int media_video_pause(void) { cnt.pause_calls++; snap.state = MEDIA_VIDEO_STATE_PAUSED; return 0; }
int media_video_next(void) { cnt.next_calls++; return 0; }
int media_video_previous(void) { cnt.prev_calls++; return 0; }
int media_video_stop(void) { cnt.stop_calls++; snap.state = MEDIA_VIDEO_STATE_STOPPED; return 0; }
int media_video_seek(int ms) { cnt.seek_calls++; cnt.last_seek = ms; snap.position_ms = ms; return 0; }

int media_video_set_repeat(media_video_repeat_t r)
{
    cnt.repeat_calls++;
    snap.repeat = r;
    return 0;
}

void media_video_storage_event(bool m, const char *p) { (void)m; (void)p; }

void media_video_get_snapshot(media_video_snapshot_t *s)
{
    *s = snap;
    s->restricted = !snap.can_watch;
}
