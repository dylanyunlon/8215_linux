#include <string>
#include <atomic>
#include <stdio.h>
#include <stdlib.h>
#include <thread>
#include <unistd.h>

#include "atcsurface.h"
#include "check.h"
#include "fake_vendor.h"
#include "video_player.h"

namespace {

struct Rec {
    std::atomic<int> last_state;
    std::atomic<int> state_events;
    std::atomic<int> ended;
    std::atomic<int> stopped;
    std::atomic<int> last_reason;
    std::atomic<int> last_detail;
    std::atomic<int> reason_events;
};

void rec_clear(Rec *r)
{
    r->last_state = 0;
    r->state_events = 0;
    r->ended = 0;
    r->stopped = 0;
    r->last_reason = 0;
    r->last_detail = 0;
    r->reason_events = 0;
}

void on_state(VideoState s, void *u)
{
    Rec *r = static_cast<Rec *>(u);
    r->last_state = (int)s;
    r->state_events++;
    if (s == VIDEO_STATE_ENDED) r->ended++;
    if (s == VIDEO_STATE_STOPPED) r->stopped++;
}

void on_reason(VideoReason reason, int detail, void *u)
{
    Rec *r = static_cast<Rec *>(u);
    r->last_reason = (int)reason;
    r->last_detail = detail;
    r->reason_events++;
}

VideoPlayer *make(Rec *rec, VideoPlayerConfig *cfg_out)
{
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    cfg.prefer = VIDEO_PREFER_HW;
    cfg.hw_start_timeout_ms = 400;
    cfg.hw_settle_ms = 60;
    if (cfg_out) *cfg_out = cfg;
    rec_clear(rec);
    VideoPlayer *p = video_player_create(&cfg);
    video_player_set_state_callback(p, on_state, rec);
    video_player_set_reason_callback(p, on_reason, rec);
    return p;
}

void fresh()
{
    fake_vendor_reset();
    fake_surface_reset();
}

void test_open_play_clock()
{
    fresh();
    Rec rec;
    VideoPlayer *p = make(&rec, nullptr);
    CHECK_EQ(video_player_open(p, "/media/ext_sdcard2/a.mp4"), 0);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_READY);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    CHECK_EQ(fake_surface_stats()->created, 1);
    CHECK_EQ(fake_surface_stats()->last_fmt, ATC_PIX_FMT_NV12M_PRIVATE1);
    CHECK_EQ(fake_surface_stats()->zorder, 3);
    CHECK_EQ(fake_surface_stats()->w, 1024);
    CHECK_EQ(fake_surface_stats()->h, 600);
    CHECK_EQ(fake_surface_stats()->shown, 0);
    CHECK(fake_vendor()->reset_calls >= 1);
    CHECK_EQ(fake_vendor()->surface_calls, 1);
    CHECK_EQ(strcmp(fake_vendor()->last_uri, "/media/ext_sdcard2/a.mp4"), 0);
    CHECK_EQ(video_player_get_duration_ms(p), 120000);
    CHECK_EQ(video_player_get_position_ms(p), 0);

    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    SLEEP_MS(300);
    int pos = video_player_get_position_ms(p);
    CHECK(pos >= 200 && pos <= 700);

    CHECK_EQ(video_player_pause(p), 0);
    SLEEP_MS(30);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PAUSED);
    int frozen = video_player_get_position_ms(p);
    SLEEP_MS(200);
    CHECK_EQ(video_player_get_position_ms(p), frozen);

    CHECK_EQ(video_player_resume(p), 0);
    SLEEP_MS(30);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    SLEEP_MS(200);
    CHECK(video_player_get_position_ms(p) > frozen + 150);

    CHECK_EQ(video_player_stop(p), 0);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_STOPPED);
    CHECK_EQ(rec.ended, 0);
    CHECK_EQ(video_player_get_position_ms(p), 0);
    video_player_destroy(p);
    CHECK_EQ(fake_vendor()->live_players, 0);
    CHECK_EQ(fake_surface_stats()->released, 1);
}

void test_window_show_hide()
{
    fresh();
    Rec rec;
    VideoPlayer *p = make(&rec, nullptr);
    CHECK_EQ(video_player_set_window(p, 10, 20, 640, 360), 0);
    CHECK_EQ(video_player_set_zorder(p, 5), 0);
    CHECK_EQ(video_player_show(p), 0);
    CHECK_EQ(video_player_open(p, "/m/a.mp4"), 0);
    CHECK_EQ(fake_surface_stats()->x, 10);
    CHECK_EQ(fake_surface_stats()->y, 20);
    CHECK_EQ(fake_surface_stats()->w, 640);
    CHECK_EQ(fake_surface_stats()->h, 360);
    CHECK_EQ(fake_surface_stats()->zorder, 5);
    CHECK_EQ(fake_surface_stats()->shown, 1);
    CHECK_EQ(video_player_hide(p), 0);
    CHECK_EQ(fake_surface_stats()->shown, 0);
    CHECK_EQ(video_player_set_window(p, 0, 0, 0, 10), -1);
    video_player_destroy(p);
}

void test_seek()
{
    fresh();
    Rec rec;
    VideoPlayer *p = make(&rec, nullptr);
    video_player_open(p, "/m/a.mp4");
    video_player_play(p);
    SLEEP_MS(100);
    fake_vendor()->seek_delay_ms = 150;
    CHECK_EQ(video_player_seek(p, 60000), 0);
    CHECK_EQ((long long)fake_vendor()->last_seek_ms, 60000);
    SLEEP_MS(60);
    CHECK_EQ(video_player_get_position_ms(p), 60000);
    SLEEP_MS(300);
    int pos = video_player_get_position_ms(p);
    CHECK(pos > 60000 && pos < 60700);
    CHECK_EQ(video_player_seek(p, 999999), 0);
    SLEEP_MS(50);
    CHECK_EQ(video_player_get_position_ms(p), 120000);
    video_player_destroy(p);
}

void test_seek_unsupported()
{
    fresh();
    Rec rec;
    VideoPlayer *p = make(&rec, nullptr);
    video_player_open(p, "/m/a.mp4");
    video_player_play(p);
    fake_vendor()->seek_unsupported_info = 1;
    CHECK_EQ(video_player_seek(p, 1000), 0);
    SLEEP_MS(60);
    CHECK_EQ(rec.last_reason, VIDEO_REASON_SEEK_UNSUPPORTED);
    CHECK_EQ(video_player_seek(p, 2000), -1);
    video_player_destroy(p);
}

void test_end_of_stream()
{
    fresh();
    Rec rec;
    VideoPlayer *p = make(&rec, nullptr);
    video_player_open(p, "/m/a.mp4");
    video_player_play(p);
    SLEEP_MS(1600);
    fake_vendor_emit_state(2);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_ENDED);
    CHECK_EQ(rec.ended, 1);
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    CHECK_EQ(fake_vendor()->open_calls, 2);
    video_player_destroy(p);
}

void test_open_failures()
{
    fresh();
    Rec rec;
    VideoPlayer *p = make(&rec, nullptr);
    fake_vendor()->open_needs_scheme = 1;
    CHECK_EQ(video_player_open(p, "/m/a.mp4"), 0);
    CHECK_EQ(strcmp(fake_vendor()->last_uri, "file:///m/a.mp4"), 0);
    CHECK_EQ(fake_vendor()->open_calls, 2);

    fake_vendor()->open_ok = 0;
    CHECK_EQ(video_player_open(p, "/m/b.mp4"), -1);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_ERROR);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_OPEN_FAILED);
    CHECK_EQ(rec.last_reason, VIDEO_REASON_OPEN_FAILED);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_NONE);

    fake_vendor()->open_ok = 1;
    fake_vendor()->surface_ok = 0;
    CHECK_EQ(video_player_open(p, "/m/c.mp4"), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_SURFACE);
    video_player_destroy(p);

    fresh();
    p = make(&rec, nullptr);
    fake_surface_stats()->fail_create = 1;
    CHECK_EQ(video_player_open(p, "/m/d.mp4"), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_SURFACE);
    video_player_destroy(p);

    fresh();
    fake_vendor()->setup_ok = 0;
    p = make(&rec, nullptr);
    CHECK_EQ(video_player_open(p, "/m/e.mp4"), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_BACKEND_UNAVAILABLE);
    video_player_destroy(p);
}

void test_play_errors()
{
    fresh();
    Rec rec;
    VideoPlayer *p = make(&rec, nullptr);
    video_player_open(p, "/m/a.mp4");
    fake_vendor()->play_mode = FAKE_PLAY_ERROR_INFO;
    fake_vendor()->error_info_type = 1;
    fake_vendor()->error_extra = 4;
    CHECK_EQ(video_player_play(p), -1);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_ERROR);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_VIDEO_CODEC);
    video_player_destroy(p);

    fresh();
    p = make(&rec, nullptr);
    video_player_open(p, "/m/a.mp4");
    fake_vendor()->play_mode = FAKE_PLAY_ERROR_STATE;
    CHECK_EQ(video_player_play(p), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_DECODER_ERROR);
    video_player_destroy(p);

    fresh();
    p = make(&rec, nullptr);
    video_player_open(p, "/m/a.mp4");
    fake_vendor()->play_mode = FAKE_PLAY_SILENT;
    CHECK_EQ(video_player_play(p), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_BACKEND_UNAVAILABLE);
    video_player_destroy(p);
}

void test_video_error_during_start()
{
    fresh();
    Rec rec;
    VideoPlayer *p = make(&rec, nullptr);
    video_player_open(p, "/m/a.mp4");
    fake_vendor()->video_err_after_ms = 40;
    CHECK_EQ(video_player_play(p), -1);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_ERROR);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_VIDEO_DATA);
    CHECK_EQ(rec.last_reason, VIDEO_REASON_VIDEO_DATA);
    CHECK_EQ(rec.last_detail, 65535);
    CHECK(fake_vendor()->stop_calls >= 1);
    video_player_destroy(p);

    fresh();
    p = make(&rec, nullptr);
    fake_vendor()->video_err_in_open = 1;
    CHECK_EQ(video_player_open(p, "/m/a.mp4"), 0);
    CHECK_EQ(video_player_play(p), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_VIDEO_DATA);
    CHECK(fake_vendor()->stop_calls >= 1);
    video_player_destroy(p);

    fresh();
    p = make(&rec, nullptr);
    video_player_open(p, "/m/a.mp4");
    fake_vendor()->video_err_after_ms = 900;
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    SLEEP_MS(1100);
    CHECK_EQ(rec.last_reason, VIDEO_REASON_VIDEO_DATA);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    video_player_destroy(p);

    fresh();
    p = make(&rec, nullptr);
    video_player_open(p, "/m/a.mp4");
    fake_vendor()->play_mode = FAKE_PLAY_OK;
    fake_vendor_emit_info(2, 65535);
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    video_player_destroy(p);
}

void write_irq_file(const char *path, long long vdec, bool with_vdec)
{
    std::string tmp = std::string(path) + ".tmp";
    FILE *f = fopen(tmp.c_str(), "w");
    fprintf(f, "           CPU0       CPU1\n  30:    1000       2000     GIC  arch_timer\n");
    if (with_vdec) fprintf(f, " 155:  %lld  0     GIC  vdec\n", vdec);
    fclose(f);
    rename(tmp.c_str(), path);
}

void test_decoder_activity_watch()
{
    const char *path = "/tmp/hcn_irq_test.txt";
    setenv("HCN_VIDEO_IRQ_FILE", path, 1);
    setenv("HCN_VIDEO_IRQ_WAIT_MS", "300", 1);

    fresh();
    write_irq_file(path, 10, true);
    Rec rec;
    VideoPlayer *p = make(&rec, nullptr);
    CHECK_EQ(video_player_open(p, "/m/a.mp4"), 0);
    CHECK_EQ(video_player_play(p), -1);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_ERROR);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_DECODER_ERROR);
    CHECK(fake_vendor()->stop_calls >= 1);
    video_player_destroy(p);

    fresh();
    write_irq_file(path, 10, true);
    p = make(&rec, nullptr);
    CHECK_EQ(video_player_open(p, "/m/a.mp4"), 0);
    std::atomic<bool> stop(false);
    std::thread bump([&] {
        long long v = 10;
        while (!stop) {
            write_irq_file(path, ++v, true);
            usleep(30000);
        }
    });
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    stop = true;
    bump.join();
    video_player_destroy(p);

    fresh();
    write_irq_file(path, 0, false);
    p = make(&rec, nullptr);
    CHECK_EQ(video_player_open(p, "/m/a.mp4"), 0);
    CHECK_EQ(video_player_play(p), 0);
    video_player_destroy(p);

    unsetenv("HCN_VIDEO_IRQ_FILE");
    unsetenv("HCN_VIDEO_IRQ_WAIT_MS");
    unlink(path);
}

void test_server_died()
{
    fresh();
    Rec rec;
    VideoPlayer *p = make(&rec, nullptr);
    video_player_open(p, "/m/a.mp4");
    video_player_play(p);
    fake_vendor_emit_error(1, 0);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_SERVER_DIED);
    video_player_destroy(p);
}

void test_stop_ignored_during_switch()
{
    fresh();
    Rec rec;
    VideoPlayer *p = make(&rec, nullptr);
    video_player_open(p, "/m/a.mp4");
    fake_vendor()->play_delay_ms = 300;
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(rec.ended, 0);
    video_player_destroy(p);
}

}

int main()
{
    test_open_play_clock();
    test_window_show_hide();
    test_seek();
    test_seek_unsupported();
    test_end_of_stream();
    test_open_failures();
    test_play_errors();
    test_video_error_during_start();
    test_decoder_activity_watch();
    test_server_died();
    test_stop_ignored_during_switch();
    REPORT();
}
