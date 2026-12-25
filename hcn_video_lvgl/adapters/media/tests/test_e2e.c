#define _GNU_SOURCE
#include <errno.h>
#include <stdatomic.h>

#include "check.h"
#include "media_video.h"

static atomic_long g_frames;

static int plat_parked(void *u) { (void)u; return 1; }

static void on_frame(const uint8_t *d, int w, int h, int stride, int fmt, long long pts, void *u)
{
    (void)d; (void)w; (void)h; (void)stride; (void)fmt; (void)pts; (void)u;
    g_frames++;
}

static int wait_state(media_video_state_t want, int timeout_ms)
{
    media_video_snapshot_t s;
    for (int i = 0; i < timeout_ms / 20; i++) {
        media_video_get_snapshot(&s);
        if (s.state == want) return 1;
        SLEEP_MS(20);
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *samples = argc > 1 ? argv[1] : "/tmp/vsamples";
    char cmd[512];
    media_video_platform_t plat;
    media_video_snapshot_t s;
    media_video_item_t items[8];
    uint32_t rev = 0;
    snprintf(cmd, sizeof(cmd),
             "rm -rf /tmp/mv_e2e && mkdir -p /tmp/mv_e2e && cp %s/h264_aac_640x360.mp4 %s/long_h264_aac.mp4 "
             "%s/mpeg4_mp3.avi %s/audio_only.mp3 /tmp/mv_e2e/",
             samples, samples, samples, samples);
    (void)!system(cmd);

    memset(&plat, 0, sizeof(plat));
    plat.is_parked = plat_parked;
    media_video_set_platform(&plat);
    CHECK_EQ(media_video_init(), 0);
    CHECK_EQ(media_video_set_frame_sink(on_frame, NULL, 1, 854, 480), 0);
    CHECK_EQ(media_video_set_window(0, 0, 1024, 600), 0);
    CHECK_EQ(media_video_set_scan_root("/tmp/mv_e2e"), 0);
    CHECK_EQ(media_video_select(true), 0);
    CHECK_EQ(media_video_rescan(), 0);
    for (int i = 0; i < 100; i++) {
        media_video_get_snapshot(&s);
        if (!s.scanning && s.count > 0) break;
        SLEEP_MS(20);
    }
    CHECK_EQ(s.count, 3);
    CHECK_EQ(media_video_get_items(0, items, 8, &rev), 3);
    CHECK_STR(items[0].title, "h264_aac_640x360");

    CHECK_EQ(media_video_play_index(0, rev), 0);
    CHECK(wait_state(MEDIA_VIDEO_STATE_PLAYING, 5000));
    media_video_get_snapshot(&s);
    CHECK_EQ(s.index, 0);
    CHECK_EQ(s.backend, 1);
    CHECK_EQ(s.duration_ms, 120000);
    SLEEP_MS(300);
    media_video_get_snapshot(&s);
    CHECK(s.position_ms >= 150);

    CHECK_EQ(media_video_pause(), 0);
    CHECK(wait_state(MEDIA_VIDEO_STATE_PAUSED, 3000));
    CHECK_EQ(media_video_play_pause(), 0);
    CHECK(wait_state(MEDIA_VIDEO_STATE_PLAYING, 3000));
    CHECK_EQ(media_video_seek(5000), 0);
    SLEEP_MS(200);
    media_video_get_snapshot(&s);
    CHECK(s.position_ms >= 5000);
    CHECK_EQ(media_video_set_repeat(MEDIA_VIDEO_REPEAT_ONE), 0);
    CHECK_EQ(media_video_next(), 0);
    SLEEP_MS(1500);
    media_video_get_snapshot(&s);
    CHECK_EQ(s.index, 1);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(media_video_stop(), 0);
    CHECK(wait_state(MEDIA_VIDEO_STATE_STOPPED, 3000));

    media_video_storage_event(false, "/tmp/mv_e2e");
    media_video_get_snapshot(&s);
    CHECK_EQ(s.count, 0);
    CHECK_EQ(media_video_select(false), 0);
    SLEEP_MS(300);
    media_video_deinit();
    media_video_get_snapshot(&s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_IDLE);
    CHECK_EQ(media_video_init(), 0);
    media_video_deinit();
    REPORT();
}
