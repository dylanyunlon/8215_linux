#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>

#include "check.h"
#include "fake_engine.h"
#include "media_video_core.h"

static const char *ROOT = "/tmp/mv_core_tree";

static void touch(const char *path)
{
    int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    (void)!write(fd, "x", 1);
    close(fd);
}

static void build_tree(void)
{
    char cmd[256];
    char p[300];
    snprintf(cmd, sizeof(cmd), "rm -rf %s && mkdir -p %s/a %s/b", ROOT, ROOT, ROOT);
    (void)!system(cmd);
    const char *names[] = {"a/v1.mp4", "a/v2.mp4", "a/v3.mkv", "b/w1.avi", "b/w2.webm"};
    for (int i = 0; i < 5; i++) {
        snprintf(p, sizeof(p), "%s/%s", ROOT, names[i]);
        touch(p);
    }
}

static mv_ctx_t *make_ctx(const media_video_platform_t *plat)
{
    media_video_engine_t e;
    fake_engine_reset();
    fake_engine_vtable(&e);
    mv_ctx_t *c = mv_ctx_create(&e, plat);
    CHECK(c != NULL);
    return c;
}

static void load_list(mv_ctx_t *c)
{
    mv_ctx_set_scan_root(c, ROOT);
    CHECK_EQ(mv_ctx_rescan(c), 0);
    for (int i = 0; i < 200; i++) {
        media_video_snapshot_t s;
        mv_ctx_get_snapshot(c, &s);
        if (!s.scanning && s.count > 0) return;
        SLEEP_MS(10);
    }
    CHECK(0);
}

static uint32_t rev(mv_ctx_t *c)
{
    media_video_snapshot_t s;
    mv_ctx_get_snapshot(c, &s);
    return s.revision;
}

static void test_create_and_scan(void)
{
    build_tree();
    media_video_engine_t e;
    fake_engine_reset();
    fake_engine()->make_create_fail = 1;
    fake_engine_vtable(&e);
    CHECK(mv_ctx_create(&e, NULL) == NULL);
    CHECK_EQ(errno, ENOTSUP);

    mv_ctx_t *c = make_ctx(NULL);
    media_video_snapshot_t s;
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_IDLE);
    CHECK_EQ(s.count, 0);
    CHECK_EQ(mv_ctx_rescan(c), -ENOENT);
    load_list(c);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.count, 5);
    CHECK_EQ(s.revision, 1);
    media_video_item_t items[8];
    uint32_t r;
    CHECK_EQ(mv_ctx_get_items(c, 0, items, 8, &r), 5);
    CHECK_EQ(r, 1);
    CHECK_STR(items[0].title, "v1");
    CHECK_STR(items[2].title, "v3");
    CHECK_STR(items[3].folder, "b");
    CHECK_EQ(mv_ctx_get_items(c, 3, items, 8, &r), 2);
    CHECK_EQ(mv_ctx_get_items(c, 9, items, 8, &r), 0);
    CHECK_EQ(mv_ctx_get_items(c, -1, items, 8, &r), -EINVAL);
    char names[4][MEDIA_VIDEO_NAME_MAX];
    CHECK_EQ(mv_ctx_get_folders(c, 0, names, 4, &r), 2);
    CHECK_STR(names[1], "b");
    CHECK_EQ(mv_ctx_rescan(c), 0);
    for (int i = 0; i < 200; i++) {
        mv_ctx_get_snapshot(c, &s);
        if (!s.scanning) break;
        SLEEP_MS(10);
    }
    CHECK_EQ(rev(c), 2);
    mv_ctx_destroy(c);
    CHECK_EQ(fake_engine()->destroy_calls, 1);
}

static void test_play_index_and_snapshot(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    uint32_t r = rev(c);
    CHECK_EQ(mv_ctx_play_index(c, 1, r + 5), -EAGAIN);
    CHECK_EQ(mv_ctx_play_index(c, 9, r), -ENOENT);
    CHECK_EQ(mv_ctx_play_index(c, 1, r), 0);
    CHECK(mv_ctx_wait_idle(c, 2000));
    media_video_snapshot_t s;
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(s.index, 1);
    CHECK_STR(s.title, "v2");
    CHECK(strstr(s.path, "/a/v2.mp4") != NULL);
    CHECK_EQ(s.duration_ms, 60000);
    CHECK_EQ(s.backend, 1);
    CHECK_EQ(s.single, 0);
    CHECK(strstr(fake_engine_last_open(), "/a/v2.mp4") != NULL);
    CHECK_EQ(fake_engine()->play_calls, 1);
    mv_ctx_destroy(c);
}

static void test_transport(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 2000);
    media_video_snapshot_t s;
    CHECK_EQ(mv_ctx_pause(c), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PAUSED);
    CHECK_EQ(fake_engine()->pause_calls, 1);
    CHECK_EQ(mv_ctx_play_pause(c), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(fake_engine()->resume_calls, 1);
    CHECK_EQ(mv_ctx_play_pause(c), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PAUSED);
    CHECK_EQ(mv_ctx_play(c), 0);
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->resume_calls, 2);

    CHECK_EQ(mv_ctx_seek(c, -5), -EINVAL);
    CHECK_EQ(mv_ctx_seek(c, 60001), -EINVAL);
    CHECK_EQ(mv_ctx_seek(c, 30000), 0);
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->last_seek, 30000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.position_ms, 30000);

    CHECK_EQ(mv_ctx_next(c), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.index, 1);
    CHECK_EQ(mv_ctx_previous(c), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.index, 0);
    CHECK_EQ(mv_ctx_previous(c), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.index, 4);

    CHECK_EQ(mv_ctx_stop(c), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_STOPPED);
    CHECK(fake_engine()->stop_calls >= 1);
    int opens = fake_engine()->open_calls;
    CHECK_EQ(mv_ctx_play(c), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(fake_engine()->open_calls, opens + 1);
    CHECK_EQ(s.index, 4);
    mv_ctx_destroy(c);
}

static void test_repeat_modes_on_end(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    media_video_snapshot_t s;
    mv_ctx_play_index(c, 3, rev(c));
    mv_ctx_wait_idle(c, 2000);

    fake_engine_emit_state(MV_ENGINE_STATE_ENDED);
    CHECK(mv_ctx_wait_idle(c, 2000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.index, 4);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    fake_engine_emit_state(MV_ENGINE_STATE_ENDED);
    CHECK(mv_ctx_wait_idle(c, 2000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.index, 0);

    CHECK_EQ(mv_ctx_set_repeat(c, MEDIA_VIDEO_REPEAT_ONE), 0);
    int opens = fake_engine()->open_calls;
    fake_engine_emit_state(MV_ENGINE_STATE_ENDED);
    CHECK(mv_ctx_wait_idle(c, 2000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.index, 0);
    CHECK_EQ(s.repeat, MEDIA_VIDEO_REPEAT_ONE);
    CHECK_EQ(fake_engine()->open_calls, opens + 1);
    mv_ctx_next(c);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.index, 1);

    CHECK_EQ(mv_ctx_set_repeat(c, MEDIA_VIDEO_REPEAT_RANDOM), 0);
    int seen[5] = {0};
    seen[1] = 1;
    for (int i = 0; i < 4; i++) {
        fake_engine_emit_state(MV_ENGINE_STATE_ENDED);
        CHECK(mv_ctx_wait_idle(c, 2000));
        mv_ctx_get_snapshot(c, &s);
        CHECK(s.index >= 0 && s.index < 5);
        CHECK_EQ(seen[s.index], 0);
        seen[s.index] = 1;
    }
    CHECK_EQ(mv_ctx_set_repeat(c, (media_video_repeat_t)7), -EINVAL);
    mv_ctx_destroy(c);
}

static void test_failed_start_hides_the_layer(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    CHECK_EQ(mv_ctx_select(c, true), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->show_calls, 1);
    CHECK_EQ(fake_engine()->hide_calls, 0);
    strcpy(fake_engine()->fail_substr, "/");
    fake_engine()->fail_reason = 18;
    mv_ctx_play_index(c, 1, rev(c));
    mv_ctx_wait_idle(c, 3000);
    media_video_snapshot_t s;
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_ERROR);
    CHECK(fake_engine()->hide_calls >= 1);
    fake_engine()->fail_substr[0] = '\0';
    mv_ctx_play_index(c, 1, rev(c));
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->show_calls, 2);
    mv_ctx_destroy(c);
}

static void test_failure_skip(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    media_video_snapshot_t s;
    strcpy(fake_engine()->fail_substr, "/a/v2");
    fake_engine()->fail_reason = 4;
    mv_ctx_play_index(c, 1, rev(c));
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(s.index, 2);
    CHECK_EQ(s.skipped, 1);
    CHECK_EQ(s.reason, 0);

    strcpy(fake_engine()->fail_substr, "/");
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 3000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_ERROR);
    CHECK_EQ(s.reason, 4);
    CHECK_EQ(s.skipped, 1 + 5);
    CHECK_EQ(fake_engine()->open_calls, 2 + 5);

    fake_engine()->fail_substr[0] = '\0';
    CHECK_EQ(mv_ctx_set_repeat(c, MEDIA_VIDEO_REPEAT_ONE), 0);
    strcpy(fake_engine()->fail_substr, "/a/v1");
    int opens = fake_engine()->open_calls;
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->open_calls, opens + 1);
    mv_ctx_destroy(c);
}

static void test_error_during_playback_moves_on(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    media_video_snapshot_t s;
    CHECK_EQ(mv_ctx_select(c, true), 0);
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 2000);
    int stops = fake_engine()->stop_calls;
    int opens = fake_engine()->open_calls;
    fake_engine_emit_state(MV_ENGINE_STATE_ERROR);
    CHECK(mv_ctx_wait_idle(c, 2000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(s.index, 1);
    CHECK_EQ(s.skipped, 1);
    CHECK_EQ(fake_engine()->open_calls, opens + 1);
    CHECK(fake_engine()->stop_calls > stops);

    mv_ctx_pause(c);
    mv_ctx_wait_idle(c, 2000);
    fake_engine_emit_state(MV_ENGINE_STATE_ERROR);
    CHECK(mv_ctx_wait_idle(c, 2000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.index, 2);
    CHECK_EQ(s.skipped, 2);

    CHECK_EQ(mv_ctx_set_repeat(c, MEDIA_VIDEO_REPEAT_ONE), 0);
    opens = fake_engine()->open_calls;
    int hides = fake_engine()->hide_calls;
    fake_engine_emit_state(MV_ENGINE_STATE_ERROR);
    CHECK(mv_ctx_wait_idle(c, 2000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_ERROR);
    CHECK_EQ(s.index, 2);
    CHECK_EQ(fake_engine()->open_calls, opens);
    CHECK(fake_engine()->hide_calls > hides);

    CHECK_EQ(mv_ctx_set_repeat(c, MEDIA_VIDEO_REPEAT_QUEUE), 0);
    mv_ctx_play_index(c, 3, rev(c));
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_stop(c);
    mv_ctx_wait_idle(c, 2000);
    opens = fake_engine()->open_calls;
    fake_engine_emit_state(MV_ENGINE_STATE_ERROR);
    CHECK(mv_ctx_wait_idle(c, 2000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_STOPPED);
    CHECK_EQ(fake_engine()->open_calls, opens);
    mv_ctx_destroy(c);
}

static void test_error_during_single_playback_stops(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    media_video_snapshot_t s;
    char p[300];
    snprintf(p, sizeof(p), "%s/a/v1.mp4", ROOT);
    CHECK_EQ(mv_ctx_play_path(c, p), 0);
    mv_ctx_wait_idle(c, 2000);
    int opens = fake_engine()->open_calls;
    fake_engine_emit_state(MV_ENGINE_STATE_ERROR);
    CHECK(mv_ctx_wait_idle(c, 2000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_ERROR);
    CHECK_EQ(s.skipped, 1);
    CHECK_EQ(fake_engine()->open_calls, opens);
    mv_ctx_destroy(c);
}

static void test_single_path(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    media_video_snapshot_t s;
    char p[300];
    snprintf(p, sizeof(p), "%s/outside.mp4", ROOT);
    touch(p);
    CHECK_EQ(mv_ctx_play_path(c, ""), -EINVAL);
    CHECK_EQ(mv_ctx_play_path(c, p), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(s.single, 1);
    CHECK_EQ(s.index, -1);
    CHECK_STR(s.title, "outside");
    fake_engine_emit_state(MV_ENGINE_STATE_ENDED);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_STOPPED);
    mv_ctx_set_repeat(c, MEDIA_VIDEO_REPEAT_ONE);
    CHECK_EQ(mv_ctx_play(c), 0);
    mv_ctx_wait_idle(c, 2000);
    int opens = fake_engine()->open_calls;
    fake_engine_emit_state(MV_ENGINE_STATE_ENDED);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(fake_engine()->open_calls, opens + 1);
    CHECK_EQ(mv_ctx_next(c), 0);
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->open_calls, opens + 1);
    mv_ctx_destroy(c);
}

static int g_acquire_rc;
static int g_acquired;
static int g_released;

static int plat_acquire(void *u) { (void)u; g_acquired++; return g_acquire_rc; }
static void plat_release(void *u) { (void)u; g_released++; }

static void test_select_and_resume(void)
{
    build_tree();
    media_video_platform_t plat;
    memset(&plat, 0, sizeof(plat));
    plat.audio_acquire = plat_acquire;
    plat.audio_release = plat_release;
    g_acquired = g_released = 0;
    g_acquire_rc = -EBUSY;
    mv_ctx_t *c = make_ctx(&plat);
    load_list(c);
    CHECK_EQ(mv_ctx_select(c, true), -EBUSY);
    CHECK_EQ(g_acquired, 1);
    g_acquire_rc = 0;
    CHECK_EQ(mv_ctx_select(c, true), 0);
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->show_calls, 1);
    mv_ctx_play_index(c, 2, rev(c));
    mv_ctx_wait_idle(c, 2000);
    fake_engine()->position_ms = 12000;
    CHECK_EQ(mv_ctx_select(c, false), 0);
    mv_ctx_wait_idle(c, 2000);
    media_video_snapshot_t s;
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_STOPPED);
    CHECK_EQ(g_released, 1);
    CHECK_EQ(fake_engine()->hide_calls, 1);
    CHECK(fake_engine()->stop_calls >= 1);
    CHECK_EQ(mv_ctx_select(c, true), 0);
    CHECK_EQ(mv_ctx_play(c), 0);
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->seek_calls, 1);
    CHECK_EQ(fake_engine()->last_seek, 12000);
    mv_ctx_play_index(c, 2, rev(c));
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->seek_calls, 1);
    mv_ctx_destroy(c);
    CHECK(g_released >= 2);
}

static void test_resume_per_file(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    fake_engine()->duration_ms = 60000;
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 2000);
    fake_engine()->position_ms = 5000;
    mv_ctx_play_index(c, 1, rev(c));
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->seek_calls, 0);
    fake_engine()->position_ms = 7000;
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->seek_calls, 1);
    CHECK_EQ(fake_engine()->last_seek, 5000);
    fake_engine()->position_ms = 500;
    mv_ctx_next(c);
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->seek_calls, 2);
    CHECK_EQ(fake_engine()->last_seek, 7000);
    fake_engine()->position_ms = 59500;
    mv_ctx_previous(c);
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->seek_calls, 2);

    fake_engine()->position_ms = 9000;
    mv_ctx_play_index(c, 2, rev(c));
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_play_index(c, 3, rev(c));
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_play_index(c, 2, rev(c));
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->seek_calls, 3);
    CHECK_EQ(fake_engine()->last_seek, 9000);
    fake_engine()->position_ms = 0;
    fake_engine_emit_state(MV_ENGINE_STATE_ENDED);
    CHECK(mv_ctx_wait_idle(c, 2000));
    media_video_snapshot_t s;
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.index, 3);
    CHECK_EQ(fake_engine()->seek_calls, 4);
    mv_ctx_play_index(c, 2, rev(c));
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->seek_calls, 4);
    mv_ctx_destroy(c);
}

static void test_missing_files_are_skipped_and_rescanned(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -f %s/a/v1.mp4 %s/a/v2.mp4 %s/a/v3.mkv", ROOT, ROOT, ROOT);
    CHECK_EQ(system(cmd), 0);
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 2000);
    media_video_snapshot_t s;
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(s.index, 3);
    CHECK_EQ(s.skipped, 3);
    CHECK_EQ(fake_engine()->open_calls, 1);
    CHECK_EQ(s.count, 5);
    mv_ctx_poll(c);
    for (int i = 0; i < 200; i++) {
        mv_ctx_get_snapshot(c, &s);
        if (!s.scanning && s.count == 2) break;
        SLEEP_MS(10);
    }
    CHECK_EQ(s.count, 2);
    CHECK_EQ(s.index, 0);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);

    build_tree();
    mv_ctx_t *d = make_ctx(NULL);
    load_list(d);
    snprintf(cmd, sizeof(cmd), "rm -f %s/a/v2.mp4", ROOT);
    CHECK_EQ(system(cmd), 0);
    mv_ctx_play_index(d, 1, rev(d));
    mv_ctx_wait_idle(d, 2000);
    mv_ctx_poll(d);
    mv_ctx_get_snapshot(d, &s);
    CHECK_EQ(s.index, 2);
    CHECK(!s.scanning);
    CHECK_EQ(s.count, 5);
    mv_ctx_destroy(d);
    mv_ctx_destroy(c);
}

static void test_reason_sequence(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    media_video_snapshot_t s;
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    uint32_t seq = s.reason_seq;
    fake_engine_emit_reason(11, 0);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(s.reason, 11);
    CHECK_EQ(s.reason_seq, seq + 1);
    fake_engine_emit_reason(15, 0);
    fake_engine_emit_reason(15, 0);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.reason, 15);
    CHECK_EQ(s.reason_seq, seq + 3);
    fake_engine_emit_reason(0, 0);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.reason_seq, seq + 3);
    strcpy(fake_engine()->fail_substr, "/");
    mv_ctx_play_index(c, 1, rev(c));
    mv_ctx_wait_idle(c, 3000);
    mv_ctx_get_snapshot(c, &s);
    CHECK(s.reason_seq > seq + 3);
    mv_ctx_destroy(c);
}

static void test_window_and_sinks(void)
{
    mv_ctx_t *c = make_ctx(NULL);
    CHECK_EQ(mv_ctx_set_window(c, 0, 0, 0, 10), -EINVAL);
    CHECK_EQ(mv_ctx_set_window(c, 10, 20, 640, 360), 0);
    CHECK_EQ(mv_ctx_set_audio_device(c, "hs_in_p"), 0);
    CHECK_EQ(mv_ctx_set_frame_sink(c, NULL, NULL, 1, 854, 480), 0);
    CHECK(mv_ctx_wait_idle(c, 2000));
    CHECK_EQ(fake_engine()->win[0], 10);
    CHECK_EQ(fake_engine()->win[2], 640);
    CHECK_EQ(fake_engine()->audio_calls, 1);
    CHECK_EQ(fake_engine()->sink_calls, 1);
    mv_ctx_destroy(c);
}

static int g_parked = 1;
static long long g_now = 0;

static int plat_parked(void *u) { (void)u; return g_parked; }
static long long plat_now(void *u) { (void)u; return g_now; }

static void test_driving_restriction(void)
{
    build_tree();
    media_video_platform_t plat;
    memset(&plat, 0, sizeof(plat));
    plat.is_parked = plat_parked;
    plat.now_ms = plat_now;
    g_parked = 1;
    g_now = 0;
    mv_ctx_t *c = make_ctx(&plat);
    load_list(c);
    media_video_snapshot_t s;
    CHECK_EQ(mv_ctx_select(c, true), 0);
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->show_calls, 1);

    g_now = 1000;
    g_parked = 0;
    mv_ctx_poll(c);
    g_now = 1500;
    mv_ctx_poll(c);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.can_watch, 1);
    CHECK_EQ(fake_engine()->pause_calls, 0);
    g_now = 1600;
    mv_ctx_poll(c);
    CHECK(mv_ctx_wait_idle(c, 2000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.can_watch, 0);
    CHECK_EQ(s.restricted, 1);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PAUSED);
    CHECK_EQ(fake_engine()->pause_calls, 1);
    CHECK_EQ(fake_engine()->hide_calls, 1);
    CHECK_EQ(mv_ctx_play_index(c, 1, rev(c)), -EACCES);
    CHECK_EQ(mv_ctx_next(c), -EACCES);
    CHECK_EQ(mv_ctx_previous(c), -EACCES);
    CHECK_EQ(mv_ctx_play(c), -EACCES);
    CHECK_EQ(mv_ctx_play_pause(c), -EACCES);
    CHECK_EQ(mv_ctx_play_path(c, "/tmp/x.mp4"), -EACCES);
    CHECK_EQ(mv_ctx_stop(c), 0);
    mv_ctx_wait_idle(c, 2000);

    g_now = 2000;
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_poll(c);
    g_parked = 1;
    g_now = 3000;
    mv_ctx_poll(c);
    g_now = 3900;
    mv_ctx_poll(c);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.can_watch, 0);
    g_now = 4000;
    mv_ctx_poll(c);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.can_watch, 1);
    CHECK_EQ(fake_engine()->show_calls, 2);
    CHECK_EQ(mv_ctx_play_index(c, 1, rev(c)), 0);
    mv_ctx_wait_idle(c, 2000);

    int pauses = fake_engine()->pause_calls;
    g_parked = 0;
    g_now = 5000;
    mv_ctx_poll(c);
    g_parked = 1;
    g_now = 5400;
    mv_ctx_poll(c);
    g_now = 5700;
    mv_ctx_poll(c);
    g_now = 6500;
    mv_ctx_poll(c);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.can_watch, 1);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(fake_engine()->pause_calls, pauses);
    mv_ctx_destroy(c);
}

static void test_driving_watch_setting(void)
{
    build_tree();
    media_video_platform_t plat;
    memset(&plat, 0, sizeof(plat));
    plat.is_parked = plat_parked;
    plat.now_ms = plat_now;
    g_parked = 0;
    g_now = 0;
    mv_ctx_t *c = make_ctx(&plat);
    load_list(c);
    media_video_snapshot_t s;
    mv_ctx_set_driving_watch(c, true);
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 2000);
    for (int i = 1; i <= 5; i++) {
        g_now = i * 1000;
        mv_ctx_poll(c);
    }
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.can_watch, 1);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(fake_engine()->pause_calls, 0);
    mv_ctx_set_driving_watch(c, false);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.can_watch, 0);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PAUSED);
    CHECK_EQ(fake_engine()->pause_calls, 1);
    mv_ctx_set_driving_watch(c, true);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.can_watch, 1);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(fake_engine()->resume_calls, 1);
    mv_ctx_destroy(c);
}

static void test_restriction_during_open(void)
{
    build_tree();
    media_video_platform_t plat;
    memset(&plat, 0, sizeof(plat));
    plat.is_parked = plat_parked;
    plat.now_ms = plat_now;
    g_parked = 1;
    g_now = 0;
    mv_ctx_t *c = make_ctx(&plat);
    load_list(c);
    media_video_snapshot_t s;
    fake_engine()->open_delay_ms = 400;
    mv_ctx_play_index(c, 2, rev(c));
    SLEEP_MS(100);
    g_parked = 0;
    g_now = 1000;
    mv_ctx_poll(c);
    g_now = 1700;
    mv_ctx_poll(c);
    CHECK(mv_ctx_wait_idle(c, 3000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PAUSED);
    CHECK_EQ(fake_engine()->play_calls, 0);
    g_parked = 1;
    g_now = 2000;
    mv_ctx_poll(c);
    g_now = 3100;
    mv_ctx_poll(c);
    CHECK(mv_ctx_wait_idle(c, 3000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(fake_engine()->play_calls, 1);
    mv_ctx_destroy(c);
}

static void test_storage_removal(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    media_video_snapshot_t s;
    uint32_t r = rev(c);
    mv_ctx_play_index(c, 3, r);
    mv_ctx_wait_idle(c, 2000);
    int stops = fake_engine()->stop_calls;

    mv_ctx_storage_event(c, false, "/tmp/mv_core_tree2");
    mv_ctx_storage_event(c, false, "/tmp/mv_core");
    mv_ctx_storage_event(c, false, "");
    mv_ctx_storage_event(c, false, NULL);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(s.count, 5);
    CHECK_EQ(s.revision, r);
    CHECK_EQ(fake_engine()->stop_calls, stops);

    mv_ctx_storage_event(c, false, "/tmp/mv_core_tree/b");
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_STOPPED);
    CHECK_EQ(s.count, 3);
    CHECK_EQ(s.revision, r + 1);
    CHECK_EQ(s.index, -1);
    CHECK_STR(s.path, "");
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->stop_calls, stops + 1);
    media_video_item_t items[8];
    CHECK_EQ(mv_ctx_get_items(c, 0, items, 8, &r), 3);
    CHECK_STR(items[2].title, "v3");

    CHECK_EQ(mv_ctx_play(c), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_PLAYING);
    CHECK_EQ(s.index, 0);

    mv_ctx_pause(c);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_storage_event(c, false, ROOT);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_STOPPED);
    CHECK_EQ(s.count, 0);
    CHECK_EQ(fake_engine()->stop_calls, stops + 2);
    mv_ctx_destroy(c);
}

static void test_single_removed(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    media_video_snapshot_t s;
    char p[300];
    snprintf(p, sizeof(p), "%s/outside.mp4", ROOT);
    mv_ctx_play_path(c, p);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.single, 1);
    mv_ctx_storage_event(c, false, ROOT);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_STOPPED);
    CHECK_EQ(s.single, 0);
    CHECK_STR(s.path, "");
    CHECK_EQ(mv_ctx_play(c), 0);
    mv_ctx_wait_idle(c, 2000);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_STOPPED);
    mv_ctx_destroy(c);
}

static void test_removal_during_open(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    media_video_snapshot_t s;
    fake_engine()->open_delay_ms = 300;
    mv_ctx_play_index(c, 0, rev(c));
    SLEEP_MS(80);
    mv_ctx_storage_event(c, false, ROOT);
    CHECK(mv_ctx_wait_idle(c, 3000));
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_STOPPED);
    CHECK_EQ(fake_engine()->play_calls, 0);
    CHECK(fake_engine()->stop_calls >= 1);
    mv_ctx_destroy(c);
}

static void test_mount_rescan(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    media_video_snapshot_t s;
    mv_ctx_storage_event(c, true, ROOT);
    for (int i = 0; i < 200; i++) {
        mv_ctx_get_snapshot(c, &s);
        if (!s.scanning && s.count > 0) break;
        SLEEP_MS(10);
    }
    CHECK_EQ(s.count, 5);
    uint32_t r = s.revision;
    mv_ctx_storage_event(c, true, "/tmp/some_other_mount");
    SLEEP_MS(100);
    mv_ctx_get_snapshot(c, &s);
    CHECK_EQ(s.revision, r);
    mv_ctx_destroy(c);
}

static void test_unmount_cancels_scan(void)
{
    build_tree();
    for (int i = 0; i < 20; i++) {
        mv_ctx_t *c = make_ctx(NULL);
        media_video_snapshot_t s;
        mv_ctx_set_scan_root(c, ROOT);
        mv_ctx_rescan(c);
        mv_ctx_storage_event(c, false, ROOT);
        for (int k = 0; k < 200; k++) {
            mv_ctx_get_snapshot(c, &s);
            if (!s.scanning) break;
            SLEEP_MS(5);
        }
        CHECK_EQ(s.count, 0);
        mv_ctx_destroy(c);
    }
}

static void test_layer_follows_playback(void)
{
    build_tree();
    mv_ctx_t *c = make_ctx(NULL);
    load_list(c);
    CHECK_EQ(mv_ctx_select(c, true), 0);
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->show_calls, 1);
    mv_ctx_play_index(c, 0, rev(c));
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->show_calls, 1);
    mv_ctx_stop(c);
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->hide_calls, 1);
    mv_ctx_stop(c);
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->hide_calls, 1);
    mv_ctx_play_index(c, 1, rev(c));
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->show_calls, 2);
    mv_ctx_storage_event(c, false, ROOT);
    mv_ctx_wait_idle(c, 2000);
    CHECK_EQ(fake_engine()->hide_calls, 2);
    mv_ctx_destroy(c);
}

int main(void)
{
    test_create_and_scan();
    test_play_index_and_snapshot();
    test_transport();
    test_repeat_modes_on_end();
    test_failed_start_hides_the_layer();
    test_failure_skip();
    test_error_during_playback_moves_on();
    test_error_during_single_playback_stops();
    test_single_path();
    test_select_and_resume();
    test_resume_per_file();
    test_missing_files_are_skipped_and_rescanned();
    test_reason_sequence();
    test_window_and_sinks();
    test_driving_restriction();
    test_driving_watch_setting();
    test_restriction_during_open();
    test_storage_removal();
    test_single_removed();
    test_removal_during_open();
    test_mount_rescan();
    test_unmount_cancels_scan();
    test_layer_follows_playback();
    REPORT();
}
