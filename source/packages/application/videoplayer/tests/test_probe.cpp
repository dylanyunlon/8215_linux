#include <atomic>
#include <string>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include "atcsurface.h"
#include "check.h"
#include "fake_vendor.h"
#include "video_internal.h"
#include "video_player.h"

namespace {

std::string g_dir;

std::string sample(const char *name) { return g_dir + "/" + name; }

void test_probe_fields()
{
    VideoMediaInfo mi;
    CHECK_EQ(video_player_probe(sample("h264_aac_640x360.mp4").c_str(), &mi), 0);
    CHECK(strstr(mi.container, "mp4") != nullptr);
    CHECK_EQ(mi.has_video, 1);
    CHECK_EQ(mi.has_audio, 1);
    CHECK_EQ(strcmp(mi.video_codec, "h264"), 0);
    CHECK_EQ(strcmp(mi.audio_codec, "aac"), 0);
    CHECK_EQ(mi.width, 640);
    CHECK_EQ(mi.height, 360);
    CHECK_EQ(mi.fps_x100, 2500);
    CHECK_EQ(mi.audio_rate, 44100);
    CHECK_EQ(mi.audio_channels, 2);
    CHECK_NEAR(mi.duration_ms, 1000, 150);
    CHECK(mi.video_bitrate_kbps > 50);

    CHECK_EQ(video_player_probe(sample("mpeg4_mp3.avi").c_str(), &mi), 0);
    CHECK_EQ(strcmp(mi.video_codec, "mpeg4"), 0);
    CHECK_EQ(strcmp(mi.audio_codec, "mp3"), 0);
    CHECK_EQ(strcmp(mi.container, "avi"), 0);

    CHECK_EQ(video_player_probe(sample("h264_ac3.mkv").c_str(), &mi), 0);
    CHECK(strstr(mi.container, "matroska") != nullptr);
    CHECK_EQ(strcmp(mi.audio_codec, "ac3"), 0);

    CHECK_EQ(video_player_probe(sample("mpeg2_ps.mpg").c_str(), &mi), 0);
    CHECK(mi.has_video == 1 || mi.probe_incomplete == 1);
    if (mi.has_video) CHECK_EQ(strcmp(mi.video_codec, "mpeg2video"), 0);

    CHECK_EQ(video_player_probe(sample("audio_only.mp3").c_str(), &mi), 0);
    CHECK_EQ(mi.probe_incomplete, 0);
    CHECK_EQ(mi.has_video, 0);
    CHECK_EQ(mi.has_audio, 1);

    CHECK_EQ(video_player_probe("/nonexistent/file.mp4", &mi), -1);
    CHECK_EQ(video_player_probe(nullptr, &mi), -1);
}

void test_check_table()
{
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    VideoMediaInfo mi;
    memset(&mi, 0, sizeof(mi));
    VideoBackend b;
    VideoReason r;

    mi.has_video = 1;
    strcpy(mi.video_codec, "h264");
    mi.width = 1280;
    mi.height = 720;
    mi.fps_x100 = 3000;
    mi.video_bitrate_kbps = 4000;
    CHECK_EQ(video_player_check(&cfg, &mi, &b, &r), 0);
    CHECK_EQ(b, VIDEO_BACKEND_HW);
    CHECK_EQ(r, VIDEO_REASON_NONE);

    mi.width = 3840;
    mi.height = 2160;
    CHECK_EQ(video_player_check(&cfg, &mi, &b, &r), -1);
    CHECK_EQ(r, VIDEO_REASON_VIDEO_RESOLUTION);

    mi.width = 1280;
    mi.height = 720;
    mi.fps_x100 = 12000;
    CHECK_EQ(video_player_check(&cfg, &mi, &b, &r), -1);
    CHECK_EQ(r, VIDEO_REASON_VIDEO_FRAMERATE);

    mi.fps_x100 = 3000;
    strcpy(mi.video_codec, "vp9");
    CHECK_EQ(video_player_check(&cfg, &mi, &b, &r), -1);
    CHECK_EQ(r, VIDEO_REASON_VIDEO_CODEC);

    strcpy(mi.video_codec, "hevc");
    CHECK_EQ(video_player_check(&cfg, &mi, &b, &r), -1);
    CHECK_EQ(r, VIDEO_REASON_VIDEO_CODEC);
    strcpy(mi.video_codec, "vp9");

    mi.has_video = 0;
    CHECK_EQ(video_player_check(&cfg, &mi, &b, &r), -1);
    CHECK_EQ(r, VIDEO_REASON_NO_VIDEO_STREAM);

    mi.has_video = 1;
    strcpy(mi.video_codec, "h264");
    cfg.prefer = VIDEO_PREFER_SOFT;
    CHECK_EQ(video_player_check(&cfg, &mi, &b, &r), -1);
    CHECK_EQ(r, VIDEO_REASON_BACKEND_UNAVAILABLE);

    CHECK(video_codec_listed("a,b,c", "b"));
    CHECK(!video_codec_listed("a,b,c", "bc"));
    CHECK(!video_codec_listed("a,b,c", ""));
    CHECK(video_codec_listed("", "anything"));
    CHECK(video_codec_listed(nullptr, "anything"));
}

void test_probe_of_a_huge_picture_stays_small()
{
    const char *names[] = {"h264_4k.mp4", "h264_1080p.mp4"};
    for (const char *name : names) {
        std::string path = sample(name);
        pid_t pid = fork();
        if (pid == 0) {
            struct rusage a, b;
            VideoMediaInfo mi;
            getrusage(RUSAGE_SELF, &a);
            int rc = video_player_probe(path.c_str(), &mi);
            getrusage(RUSAGE_SELF, &b);
            long delta_mb = (b.ru_maxrss - a.ru_maxrss) / 1024;
            if (rc != 0 || mi.width < 1920) _exit(250);
            _exit(delta_mb > 240 ? 240 : (int)delta_mb);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        CHECK(WIFEXITED(st));
        int delta = WIFEXITED(st) ? WEXITSTATUS(st) : 255;
        fprintf(stderr, "probe peak memory growth for %s: %d MB\n", name, delta);
        CHECK(delta < 250);
        CHECK(delta <= 12);
    }
}

void test_incomplete_probe_policy()
{
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    VideoMediaInfo mi;
    memset(&mi, 0, sizeof(mi));
    strcpy(mi.container, "mpeg");
    mi.has_audio = 1;
    mi.probe_incomplete = 1;
    VideoBackend b;
    VideoReason r;
    CHECK_EQ(video_player_check(&cfg, &mi, &b, &r), -1 + 1);
    CHECK_EQ(b, VIDEO_BACKEND_HW);
    cfg.prefer = VIDEO_PREFER_SOFT;
    CHECK_EQ(video_player_check(&cfg, &mi, &b, &r), -1);
    mi.probe_incomplete = 0;
    cfg.prefer = VIDEO_PREFER_AUTO;
    CHECK_EQ(video_player_check(&cfg, &mi, &b, &r), -1);
    CHECK_EQ(r, VIDEO_REASON_NO_VIDEO_STREAM);
}

void test_reason_map()
{
    int d = 0;
    CHECK_EQ(video_reason_from_info(0, 0, &d), VIDEO_REASON_SEEK_UNSUPPORTED);
    CHECK_EQ(video_reason_from_info(1, 1, &d), VIDEO_REASON_VIDEO_RESOLUTION);
    CHECK_EQ(video_reason_from_info(1, 4, &d), VIDEO_REASON_VIDEO_CODEC);
    CHECK_EQ(video_reason_from_info(2, 9, &d), VIDEO_REASON_AUDIO_CODEC);
    CHECK_EQ(video_reason_from_info(2, 12, &d), VIDEO_REASON_AUDIO_PARSER);
    CHECK_EQ(video_reason_from_info(3, 0, &d), VIDEO_REASON_NONE);
    int packed_audio = (1 << 24) | (3 << 16) | 0x2a;
    CHECK_EQ(video_reason_from_info(2, packed_audio, &d), VIDEO_REASON_AUDIO_DATA);
    CHECK_EQ(d, 0x2a);
    int packed_video = (0 << 24) | (3 << 16) | 0x11;
    CHECK_EQ(video_reason_from_info(1, packed_video, &d), VIDEO_REASON_VIDEO_DATA);
    CHECK_EQ(d, 0x11);
    CHECK_EQ(video_reason_from_error(1, 0, &d), VIDEO_REASON_SERVER_DIED);
    CHECK_EQ(video_reason_from_error(0, 5, &d), VIDEO_REASON_VIDEO_PROFILE);
    CHECK_EQ(video_reason_from_error(0, packed_audio, &d), VIDEO_REASON_AUDIO_DATA);
    CHECK_EQ(strcmp(video_reason_name(VIDEO_REASON_VIDEO_CODEC), "video_codec"), 0);
    CHECK_EQ(strcmp(video_reason_name((VideoReason)999), "unknown"), 0);
    CHECK_EQ(strcmp(video_state_name(VIDEO_STATE_ENDED), "ended"), 0);
}

struct Rec {
    std::atomic<int> reason;
    std::atomic<int> detail;
};

void on_reason(VideoReason r, int d, void *u)
{
    Rec *rec = static_cast<Rec *>(u);
    rec->reason = (int)r;
    rec->detail = d;
}

void test_engine_selection()
{
    fake_vendor_reset();
    fake_surface_reset();
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    cfg.prefer = VIDEO_PREFER_AUTO;
    VideoPlayer *p = video_player_create(&cfg);
    Rec rec;
    rec.reason = 0;
    rec.detail = 0;
    video_player_set_reason_callback(p, on_reason, &rec);

    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    CHECK_EQ(fake_surface_stats()->last_w, 640);
    CHECK_EQ(fake_surface_stats()->last_h, 360);
    VideoMediaInfo mi;
    CHECK_EQ(video_player_get_info(p, &mi), 0);
    CHECK_EQ(mi.width, 640);

    CHECK_EQ(video_player_open(p, sample("h264_1080p.mp4").c_str()), 0);
    CHECK_EQ(fake_surface_stats()->last_w, 1920);

    int opens = fake_vendor()->open_calls;
    CHECK_EQ(video_player_open(p, sample("h264_4k.mp4").c_str()), -1);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_ERROR);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_VIDEO_RESOLUTION);
    CHECK_EQ(rec.reason, VIDEO_REASON_VIDEO_RESOLUTION);
    CHECK_EQ(rec.detail, (4096 << 16) | 2160);
    CHECK_EQ(fake_vendor()->open_calls, opens);

    CHECK_EQ(video_player_open(p, sample("h264_120fps.mp4").c_str()), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_VIDEO_FRAMERATE);

    CHECK_EQ(video_player_open(p, sample("vp9.webm").c_str()), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_VIDEO_CODEC);

    CHECK_EQ(video_player_open(p, sample("audio_only.mp3").c_str()), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_NO_VIDEO_STREAM);

    CHECK_EQ(video_player_open(p, sample("mpeg2_ps.mpg").c_str()), 0);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);

    CHECK_EQ(video_player_open(p, sample("mpeg4_mp3.avi").c_str()), 0);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    CHECK_EQ(fake_surface_stats()->x, 112);
    CHECK_EQ(fake_surface_stats()->y, 0);
    CHECK_EQ(fake_surface_stats()->w, 800);
    CHECK_EQ(fake_surface_stats()->h, 600);
    fake_vendor()->duration_us = 500000;
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    CHECK(video_player_get_duration_ms(p) >= 900);
    fake_vendor()->duration_us = 120000000LL;
    CHECK_EQ(video_player_open(p, sample("h264_1080p.mp4").c_str()), 0);
    CHECK_EQ(fake_surface_stats()->x, 0);
    CHECK_EQ(fake_surface_stats()->y, 12);
    CHECK_EQ(fake_surface_stats()->w, 1024);
    CHECK_EQ(fake_surface_stats()->h, 576);
    CHECK_EQ(video_player_set_window(p, 0, 0, 800, 600), 0);
    CHECK_EQ(fake_surface_stats()->x, 0);
    CHECK_EQ(fake_surface_stats()->y, 75);
    CHECK_EQ(fake_surface_stats()->w, 800);
    CHECK_EQ(fake_surface_stats()->h, 450);
    CHECK_EQ(video_player_set_window(p, 0, 0, 1024, 600), 0);

    CHECK_EQ(video_player_open(p, "/nonexistent/x.mp4"), 0);
    CHECK_EQ(video_player_get_info(p, &mi), -1);
    video_player_destroy(p);

    fake_vendor_reset();
    cfg.prefer = VIDEO_PREFER_SOFT;
    p = video_player_create(&cfg);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_BACKEND_UNAVAILABLE);
    CHECK_EQ(video_player_open(p, "/nonexistent/x.mp4"), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_OPEN_FAILED);
    video_player_destroy(p);
}

}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: test_probe <sample_dir>\n");
        return 2;
    }
    g_dir = argv[1];
    test_probe_fields();
    test_check_table();
    test_incomplete_probe_policy();
    test_probe_of_a_huge_picture_stays_small();
    test_reason_map();
    test_engine_selection();
    REPORT();
}
