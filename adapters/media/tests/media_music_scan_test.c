#include "media_music_backend.h"
#include "sdk_fixture.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void delay_ms(int milliseconds)
{
    struct timespec delay = {milliseconds / 1000, (milliseconds % 1000) * 1000000L};
    nanosleep(&delay, NULL);
}

static vs_music_snapshot_t wait_snapshot(int count, vs_music_state_t state, bool scanning)
{
    vs_music_snapshot_t snapshot;
    for (int attempt = 0; attempt < 200; attempt++) {
        media_music_backend_snapshot(&snapshot);
        if (snapshot.count == count && snapshot.state == state && snapshot.scanning == scanning)
            return snapshot;
        delay_ms(10);
    }
    fprintf(stderr, "wait count=%d state=%d scanning=%d; got=%d/%d/%d error=%d\n", count, state,
            scanning, snapshot.count, snapshot.state, snapshot.scanning, snapshot.last_error);
    assert(0);
    return snapshot;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
#ifdef _WIN32
    assert(_putenv_s("HCN_MUSIC_CACHE_DIR", argv[1]) == 0);
#else
    assert(setenv("HCN_MUSIC_CACHE_DIR", argv[1], 1) == 0);
#endif
    media_test_cache_reads(false);
    media_test_scan_size(80);
    media_test_hold_scan(true);
    assert(media_music_backend_init() == 0);
    media_music_backend_enable(true);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_PLAY, 0) == 0);
    vs_music_snapshot_t snapshot = wait_snapshot(8, VS_MUSIC_PLAYING, true);
    assert(snapshot.index == 0);
    assert(strcmp(snapshot.title, "SDK track 1") == 0);
    int play_count = media_test_play_count();
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_PAUSE, 0) == 0);
    (void)wait_snapshot(8, VS_MUSIC_PAUSED, true);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_NEXT, 0) == 0);
    snapshot = wait_snapshot(8, VS_MUSIC_PLAYING, true);
    assert(snapshot.index == 1);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_SEEK, 42000) == 0);
    for (int attempt = 0; attempt < 100; attempt++) {
        media_music_backend_snapshot(&snapshot);
        if (snapshot.position_ms == 42000)
            break;
        delay_ms(10);
    }
    assert(snapshot.position_ms == 42000);
    play_count = media_test_play_count();
    uint32_t old_revision = snapshot.catalogue_revision;
    media_test_hold_scan(false);
    snapshot = wait_snapshot(80, VS_MUSIC_PLAYING, false);
    assert(snapshot.index == 1 && snapshot.position_ms == 42000);
    assert(media_test_play_count() == play_count);
    assert(snapshot.catalogue_revision != old_revision);
    vs_music_track_t tracks[6];
    uint32_t revision;
    assert(media_music_backend_get_tracks(72, tracks, 6, &revision) == 6);
    assert(strcmp(tracks[0].title, "SDK track 73") == 0);
    assert(media_music_backend_play_index(1, old_revision) == -EAGAIN);
    media_test_scan_size(16);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_SCAN, 0) == 0);
    snapshot = wait_snapshot(16, VS_MUSIC_PLAYING, false);
    assert(snapshot.index == 1 && snapshot.position_ms == 42000);
    assert(media_test_play_count() == play_count);
    media_music_backend_deinit();

    /* 同卷缓存先发布；后台扫描完全阻塞时仍可立即播放缓存曲目。 */
    media_test_cache_reads(true);
    media_test_slow_scan(true);
    assert(media_music_backend_init() == 0);
    media_music_backend_enable(true);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_PLAY, 0) == 0);
    snapshot = wait_snapshot(16, VS_MUSIC_PLAYING, true);
    assert(snapshot.index == 0);
    media_music_backend_enable(false);
    (void)wait_snapshot(16, VS_MUSIC_PAUSED, false);
    media_music_backend_deinit();

    /* 换卷后不允许加载上一张卡的缓存。 */
    media_test_volume(2);
    play_count = media_test_play_count();
    assert(media_music_backend_init() == 0);
    media_music_backend_enable(true);
    assert(media_music_backend_command(MEDIA_MUSIC_COMMAND_PLAY, 0) == 0);
    for (int attempt = 0; attempt < 100; attempt++) {
        media_music_backend_snapshot(&snapshot);
        if (snapshot.scanning)
            break;
        delay_ms(10);
    }
    assert(snapshot.scanning);
    delay_ms(200);
    media_music_backend_snapshot(&snapshot);
    assert(snapshot.count == 0 && media_test_play_count() == play_count);
    media_test_hold_scan(true);
    media_test_slow_scan(false);
    (void)wait_snapshot(8, VS_MUSIC_PLAYING, true);
    media_test_mount(false);
    (void)wait_snapshot(0, VS_MUSIC_STOPPED, false);
    media_test_hold_scan(false);
    delay_ms(200);
    media_music_backend_snapshot(&snapshot);
    assert(snapshot.count == 0 && !snapshot.scanning);
    media_music_backend_deinit();
    media_test_slow_scan(false);
    media_test_cache_cleanup();
    puts("PASS: first 8 tracks play before scan completes; pause/next remain responsive; "
         "catalogue growth preserves track/position; per-volume cache and cancellation");
    return 0;
}
