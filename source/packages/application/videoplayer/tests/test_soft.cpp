#include <algorithm>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <time.h>
#include <vector>

#include "atcsurface.h"
#include "check.h"
#include "fake_vendor.h"
#include "video_audio.h"
#include "video_backend.h"
#include "video_player.h"

namespace {

std::string g_dir;
std::string g_filter;

bool want(const char *name) { return g_filter.empty() || strstr(name, g_filter.c_str()) != nullptr; }

std::string sample(const char *name) { return g_dir + "/" + name; }

long long mono_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

struct Shared {
    std::mutex m;
    std::vector<long long> pts;
    int width = 0;
    int height = 0;
    int stride = 0;
    int fmt = 0;
    int nonzero = 0;
    int slow_ms = 0;
    int first_pos = -1;
    std::vector<int> states;
    std::vector<int> reasons;
    std::atomic<int> ended{0};
    std::atomic<long long> audio_frames{0};
    std::atomic<int> audio_opened{0};
    std::atomic<int> audio_flushes{0};
    int audio_open_ok = 1;
};

Shared *g_sh = nullptr;
VideoPlayer *g_probe = nullptr;

class PacedAudio : public AudioSink {
public:
    PacedAudio() : written_(0), start_(0), paused_(false), paused_at_(0), rate_(44100), aborted_(false) {}
    bool open(int rate, int channels) override
    {
        (void)channels;
        if (!g_sh->audio_open_ok) return false;
        rate_ = rate;
        start_ = mono_ms();
        g_sh->audio_opened++;
        return true;
    }
    int write(const int16_t *s, int frames) override
    {
        (void)s;
        if (written_ == 0) start_ = mono_ms();
        written_ += frames;
        g_sh->audio_frames += frames;
        for (;;) {
            if (aborted_) return -1;
            if (!paused_ && queued_ms() <= 100) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return frames;
    }
    int delay_ms() override { return (int)std::max(0LL, queued_ms()); }
    void pause(bool on) override
    {
        if (on && !paused_) {
            paused_at_ = mono_ms();
            paused_ = true;
        } else if (!on && paused_) {
            start_ = start_ + (mono_ms() - paused_at_);
            paused_ = false;
        }
    }
    void flush() override
    {
        written_ = 0;
        start_ = mono_ms();
        g_sh->audio_flushes++;
    }
    void abort() override { aborted_ = true; }
    void close() override {}

private:
    long long queued_ms() const
    {
        long long now = paused_ ? paused_at_.load() : mono_ms();
        return written_ * 1000 / rate_ - (now - start_);
    }
    std::atomic<long long> written_;
    std::atomic<long long> start_;
    std::atomic<bool> paused_;
    std::atomic<long long> paused_at_;
    int rate_;
    std::atomic<bool> aborted_;
};

AudioSink *make_audio(const std::string &) { return new PacedAudio(); }

void on_frame(const VideoFrame *f, void *)
{
    Shared *sh = g_sh;
    if (sh->slow_ms) std::this_thread::sleep_for(std::chrono::milliseconds(sh->slow_ms));
    std::lock_guard<std::mutex> g(sh->m);
    if (sh->pts.empty() && g_probe) sh->first_pos = video_player_get_position_ms(g_probe);
    sh->pts.push_back(f->pts_ms);
    sh->width = f->width;
    sh->height = f->height;
    sh->stride = f->stride;
    sh->fmt = f->pix_fmt;
    int nz = 0;
    for (size_t i = 0; i < (size_t)f->stride * (size_t)f->height; i += 97)
        if (f->data[i]) nz++;
    sh->nonzero += nz;
}

void on_state(VideoState s, void *)
{
    std::lock_guard<std::mutex> g(g_sh->m);
    g_sh->states.push_back((int)s);
    if (s == VIDEO_STATE_ENDED) g_sh->ended++;
}

void on_reason(VideoReason r, int, void *)
{
    std::lock_guard<std::mutex> g(g_sh->m);
    g_sh->reasons.push_back((int)r);
}

bool saw_state(VideoState s)
{
    std::lock_guard<std::mutex> g(g_sh->m);
    return std::find(g_sh->states.begin(), g_sh->states.end(), (int)s) != g_sh->states.end();
}

bool saw_reason(VideoReason r)
{
    std::lock_guard<std::mutex> g(g_sh->m);
    return std::find(g_sh->reasons.begin(), g_sh->reasons.end(), (int)r) != g_sh->reasons.end();
}

size_t frame_count()
{
    std::lock_guard<std::mutex> g(g_sh->m);
    return g_sh->pts.size();
}

long long last_pts()
{
    std::lock_guard<std::mutex> g(g_sh->m);
    return g_sh->pts.empty() ? -1 : g_sh->pts.back();
}

VideoPlayer *make(Shared *sh, const VideoPlayerConfig *cfg_in, int pix_fmt = VIDEO_PIX_RGB565)
{
    g_sh = sh;
    fake_vendor_reset();
    fake_surface_reset();
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    cfg.prefer = VIDEO_PREFER_SOFT;
    if (cfg_in) cfg = *cfg_in;
    VideoPlayer *p = video_player_create(&cfg);
    video_player_set_state_callback(p, on_state, nullptr);
    video_player_set_reason_callback(p, on_reason, nullptr);
    video_player_set_frame_callback(p, on_frame, nullptr, pix_fmt, 0, 0);
    video_player_test_set_audio_factory(p, make_audio);
    return p;
}

bool wait_state(VideoPlayer *p, VideoState s, int timeout_ms)
{
    long long end = mono_ms() + timeout_ms;
    while (mono_ms() < end) {
        if (video_player_get_state(p) == s) return true;
        SLEEP_MS(10);
    }
    return video_player_get_state(p) == s;
}

void test_play_to_end()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_SOFT);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_READY);
    CHECK_NEAR(video_player_get_duration_ms(p), 1000, 150);
    long long t0 = mono_ms();
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 4000));
    long long took = mono_ms() - t0;
    CHECK(took >= 800 && took <= 2500);
    CHECK(frame_count() >= 20 && frame_count() <= 26);
    CHECK_EQ(sh.width, 640);
    CHECK_EQ(sh.height, 360);
    CHECK(sh.stride >= 1280);
    CHECK_EQ(sh.fmt, VIDEO_PIX_RGB565);
    CHECK(sh.nonzero > 0);
    CHECK(last_pts() >= 880);
    CHECK_NEAR(video_player_get_position_ms(p), video_player_get_duration_ms(p), 60);
    CHECK_NEAR(sh.audio_frames.load(), 44100, 6000);
    CHECK_EQ(sh.audio_opened.load(), 1);
    CHECK(saw_state(VIDEO_STATE_PLAYING) || video_player_get_state(p) == VIDEO_STATE_ENDED);
    CHECK_EQ(sh.ended.load(), 1);
    for (size_t i = 1; i < sh.pts.size(); i++) CHECK(sh.pts[i] > sh.pts[i - 1]);
    video_player_destroy(p);
}

void test_pause_resume()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    CHECK_EQ(video_player_open(p, sample("long_h264_aac.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    SLEEP_MS(400);
    CHECK_EQ(video_player_pause(p), 0);
    SLEEP_MS(120);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PAUSED);
    size_t n = frame_count();
    int pos = video_player_get_position_ms(p);
    SLEEP_MS(500);
    CHECK(frame_count() <= n + 1);
    CHECK_NEAR(video_player_get_position_ms(p), pos, 5);
    CHECK_EQ(video_player_resume(p), 0);
    SLEEP_MS(300);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    CHECK(frame_count() > n + 4);
    CHECK(video_player_get_position_ms(p) > pos + 200);
    CHECK_EQ(video_player_stop(p), 0);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_STOPPED);
    video_player_destroy(p);
}

void test_seek()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    CHECK_EQ(video_player_open(p, sample("long_h264_aac.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    SLEEP_MS(300);
    size_t before = frame_count();
    CHECK_EQ(video_player_seek(p, 2000), 0);
    CHECK_NEAR(video_player_get_position_ms(p), 2000, 80);
    SLEEP_MS(600);
    std::vector<long long> pts;
    {
        std::lock_guard<std::mutex> g(sh.m);
        pts = sh.pts;
    }
    CHECK(pts.size() > before);
    bool after = false;
    for (size_t i = before; i < pts.size(); i++) {
        if (pts[i] >= 1900) after = true;
        if (after) CHECK(pts[i] >= 1900);
    }
    CHECK(after);
    int pos = video_player_get_position_ms(p);
    CHECK(pos >= 2200 && pos <= 2900);
    CHECK(sh.audio_flushes.load() >= 1);
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 3000));
    video_player_destroy(p);
}

void test_seek_while_paused()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    video_player_open(p, sample("long_h264_aac.mp4").c_str());
    video_player_play(p);
    SLEEP_MS(300);
    video_player_pause(p);
    SLEEP_MS(100);
    size_t n = frame_count();
    CHECK_EQ(video_player_seek(p, 1500), 0);
    SLEEP_MS(500);
    CHECK(frame_count() >= n + 1);
    CHECK(last_pts() >= 1400);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PAUSED);
    CHECK_NEAR(video_player_get_position_ms(p), 1500, 60);
    video_player_destroy(p);
}

void test_no_audio_track()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    CHECK_EQ(video_player_open(p, sample("noaudio.mp4").c_str()), 0);
    long long t0 = mono_ms();
    CHECK_EQ(video_player_play(p), 0);
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 4000));
    long long took = mono_ms() - t0;
    CHECK(took >= 1700 && took <= 3200);
    CHECK_EQ(sh.audio_opened.load(), 0);
    CHECK(frame_count() >= 40);
    video_player_destroy(p);
}

void test_unlisted_audio_codec_plays_the_picture_without_sound()
{
    Shared sh;
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    cfg.prefer = VIDEO_PREFER_SOFT;
    cfg.soft_audio_codecs = "mp3";
    VideoMediaInfo mi;
    CHECK_EQ(video_player_probe(sample("h264_aac_640x360.mp4").c_str(), &mi), 0);
    VideoBackend kind = VIDEO_BACKEND_NONE;
    VideoReason why = VIDEO_REASON_NONE;
    CHECK_EQ(video_player_check(&cfg, &mi, &kind, &why), 0);
    CHECK_EQ(kind, VIDEO_BACKEND_SOFT);
    VideoPlayer *p = make(&sh, &cfg);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    CHECK(saw_reason(VIDEO_REASON_AUDIO_CODEC));
    CHECK_EQ(video_player_play(p), 0);
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 4000));
    CHECK(frame_count() >= 20);
    CHECK_EQ(sh.audio_opened.load(), 0);
    CHECK(!saw_state(VIDEO_STATE_ERROR));
    video_player_destroy(p);
}

void test_scaling_and_formats()
{
    Shared sh;
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    cfg.prefer = VIDEO_PREFER_SOFT;
    cfg.soft_limits.max_width = 1920;
    cfg.soft_limits.max_height = 1088;
    cfg.soft_limits.max_bitrate_kbps = 0;
    VideoPlayer *p = make(&sh, &cfg, VIDEO_PIX_BGRA);
    video_player_set_frame_callback(p, on_frame, nullptr, VIDEO_PIX_BGRA, 854, 480);
    CHECK_EQ(video_player_open(p, sample("h264_1080p.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    SLEEP_MS(200);
    int w, h, fmt, stride;
    {
        std::lock_guard<std::mutex> g(sh.m);
        w = sh.width;
        h = sh.height;
        fmt = sh.fmt;
        stride = sh.stride;
    }
    CHECK(w <= 854 && w >= 840);
    CHECK(h <= 480 && h >= 470);
    CHECK_EQ(w % 2, 0);
    CHECK_EQ(fmt, VIDEO_PIX_BGRA);
    CHECK(stride >= w * 4);
    video_player_destroy(p);
}

void test_slow_consumer_drops()
{
    Shared sh;
    sh.slow_ms = 120;
    VideoPlayer *p = make(&sh, nullptr);
    CHECK_EQ(video_player_open(p, sample("long_h264_aac.mp4").c_str()), 0);
    long long t0 = mono_ms();
    CHECK_EQ(video_player_play(p), 0);
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 7000));
    long long took = mono_ms() - t0;
    CHECK(took <= 5200);
    CHECK(frame_count() < 60);
    CHECK(last_pts() >= 2500);
    {
        std::lock_guard<std::mutex> g(sh.m);
        long long max_gap = 0;
        for (size_t i = 1; i < sh.pts.size(); i++) max_gap = std::max(max_gap, sh.pts[i] - sh.pts[i - 1]);
        CHECK(max_gap <= 700);
    }
    video_player_destroy(p);
}

void test_decode_slower_than_realtime_keeps_showing_frames()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    video_player_test_set_decode_delay(p, 80);
    CHECK_EQ(video_player_open(p, sample("long_h264_aac.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    SLEEP_MS(3500);
    size_t shown = frame_count();
    long long max_gap = 0;
    {
        std::lock_guard<std::mutex> g(sh.m);
        for (size_t i = 1; i < sh.pts.size(); i++) max_gap = std::max(max_gap, sh.pts[i] - sh.pts[i - 1]);
    }
    CHECK(shown >= 8);
    CHECK(max_gap <= 700);
    CHECK(last_pts() >= 2000);
    video_player_destroy(p);
}

void test_clock_starts_with_the_first_frame()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    g_probe = p;
    video_player_test_set_startup_delay(p, 600);
    CHECK_EQ(video_player_open(p, sample("long_h264_aac.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    SLEEP_MS(1300);
    CHECK(sh.first_pos >= 0 && sh.first_pos < 150);
    CHECK(frame_count() >= 28);
    long long max_gap = 0;
    {
        std::lock_guard<std::mutex> g(sh.m);
        for (size_t i = 1; i < sh.pts.size(); i++) max_gap = std::max(max_gap, sh.pts[i] - sh.pts[i - 1]);
    }
    CHECK(max_gap <= 120);
    g_probe = nullptr;
    video_player_destroy(p);
}

void test_stats_report_the_pipeline()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    VideoStats st;
    CHECK_EQ(video_player_get_stats(p, &st), -1);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 4000));
    CHECK_EQ(video_player_get_stats(p, &st), 0);
    CHECK(st.decoded >= 20);
    CHECK(st.rendered >= 20);
    CHECK(st.rendered <= st.decoded);
    CHECK(st.dropped <= 4);
    CHECK_EQ(st.degrade_level, 0);
    CHECK(st.sws_us_avg > 0);
    CHECK(st.late_max_ms < 200);
    video_player_destroy(p);
}

void test_slow_decode_degrades_and_recovers()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    video_player_test_set_decode_delay(p, 70);
    CHECK_EQ(video_player_open(p, sample("long_h264_aac.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    SLEEP_MS(2500);
    VideoStats st;
    CHECK_EQ(video_player_get_stats(p, &st), 0);
    CHECK(st.degrade_level >= 1);
    CHECK(st.dropped > 0);
    CHECK(st.rendered >= 8);
    video_player_destroy(p);
}

void test_large_video_starts_in_fast_mode()
{
    Shared sh;
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    cfg.prefer = VIDEO_PREFER_SOFT;
    cfg.soft_limits.max_width = 1920;
    cfg.soft_limits.max_height = 1088;
    cfg.soft_limits.max_bitrate_kbps = 0;
    VideoPlayer *p = make(&sh, &cfg);
    CHECK_EQ(video_player_open(p, sample("h264_1080p.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    VideoStats st;
    CHECK_EQ(video_player_get_stats(p, &st), 0);
    CHECK(st.degrade_level >= 1);
    video_player_destroy(p);

    sh.pts.clear();
    p = make(&sh, nullptr);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_stats(p, &st), 0);
    CHECK_EQ(st.degrade_level, 0);
    video_player_destroy(p);

    cfg.soft_fast_pixels = 0;
    p = make(&sh, &cfg);
    CHECK_EQ(video_player_open(p, sample("h264_1080p.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_stats(p, &st), 0);
    CHECK_EQ(st.degrade_level, 0);
    video_player_destroy(p);
}

int thread_nice(const char *stat_path)
{
    FILE *f = fopen(stat_path, "r");
    char buf[1024];
    int nice = 0;
    if (!f) return 0;
    if (fgets(buf, sizeof(buf), f)) {
        char *rp = strrchr(buf, ')');
        int skip = 0;
        if (rp) {
            char *q = rp + 2;
            while (*q && skip < 16) {
                while (*q && *q != ' ') q++;
                while (*q == ' ') q++;
                skip++;
            }
            sscanf(q, "%d", &nice);
        }
    }
    fclose(f);
    return nice;
}

void test_decoder_threads_run_at_lower_priority()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    int before = thread_nice("/proc/thread-self/stat");
    CHECK_EQ(video_player_open(p, sample("long_h264_aac.mp4").c_str()), 0);
    int low = 0;
    DIR *d = opendir("/proc/self/task");
    while (d) {
        struct dirent *e = readdir(d);
        if (!e) break;
        if (e->d_name[0] == '.') continue;
        char path[64];
        snprintf(path, sizeof(path), "/proc/self/task/%s/stat", e->d_name);
        if (thread_nice(path) >= before + 5) low++;
    }
    if (d) closedir(d);
    CHECK(low >= 2);
    if (geteuid() == 0) CHECK_EQ(thread_nice("/proc/thread-self/stat"), before);
    video_player_destroy(p);
}

void test_surface_sink_is_refused()
{
    Shared sh;
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    cfg.prefer = VIDEO_PREFER_SOFT;
    cfg.soft_sink = VIDEO_SOFT_SINK_SURFACE;
    cfg.soft_pix_fmt = ATC_PIX_FMT_NV12;
    VideoPlayer *p = make(&sh, &cfg);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_SURFACE);
    CHECK_EQ(fake_surface_stats()->queued, 0);
    video_player_destroy(p);
}

void test_failures()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    video_player_set_frame_callback(p, nullptr, nullptr, VIDEO_PIX_RGB565, 0, 0);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_SURFACE);
    video_player_destroy(p);

    Shared sh2;
    p = make(&sh2, nullptr);
    CHECK_EQ(video_player_open(p, sample("vp9.webm").c_str()), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_VIDEO_CODEC);
    CHECK_EQ(video_player_open(p, sample("audio_only.mp3").c_str()), -1);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_NO_VIDEO_STREAM);
    video_player_destroy(p);

    Shared sh3;
    sh3.audio_open_ok = 0;
    p = make(&sh3, nullptr);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 4000));
    CHECK(saw_reason(VIDEO_REASON_AUDIO_DEVICE));
    CHECK(frame_count() >= 20);
    video_player_destroy(p);
}

void test_destroy_during_play_and_replay()
{
    Shared sh;
    VideoPlayer *p = make(&sh, nullptr);
    video_player_open(p, sample("long_h264_aac.mp4").c_str());
    video_player_play(p);
    SLEEP_MS(200);
    video_player_destroy(p);

    Shared sh2;
    p = make(&sh2, nullptr);
    video_player_open(p, sample("noaudio.mp4").c_str());
    video_player_play(p);
    SLEEP_MS(300);
    CHECK_EQ(video_player_stop(p), 0);
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    SLEEP_MS(300);
    CHECK(frame_count() > 10);
    video_player_destroy(p);
}

VideoPlayer *make_auto(Shared *sh, const char *name_unused, VideoPlayerConfig *cfg_in)
{
    (void)name_unused;
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    cfg.prefer = VIDEO_PREFER_AUTO;
    cfg.hw_start_timeout_ms = 400;
    cfg.hw_settle_ms = 60;
    if (cfg_in) cfg = *cfg_in;
    return make(sh, &cfg);
}

void test_fallback_on_play_error()
{
    Shared sh;
    VideoPlayer *p = make_auto(&sh, nullptr, nullptr);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    fake_vendor()->play_mode = FAKE_PLAY_ERROR_INFO;
    fake_vendor()->error_info_type = 1;
    fake_vendor()->error_extra = 4;
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_SOFT);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    CHECK(!saw_state(VIDEO_STATE_ERROR));
    CHECK(sh.reasons.empty());
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_NONE);
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 4000));
    CHECK(frame_count() >= 20);
    CHECK(fake_vendor()->stop_calls >= 1);
    video_player_destroy(p);
}

void test_fallback_on_open_failure()
{
    Shared sh;
    VideoPlayer *p = make_auto(&sh, nullptr, nullptr);
    fake_vendor()->open_ok = 0;
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_SOFT);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_READY);
    CHECK(sh.reasons.empty());
    CHECK_EQ(video_player_play(p), 0);
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 4000));
    video_player_destroy(p);
}

void test_no_fallback_when_soft_cannot_play()
{
    Shared sh;
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    cfg.prefer = VIDEO_PREFER_AUTO;
    cfg.hw_start_timeout_ms = 400;
    cfg.hw_settle_ms = 60;
    cfg.soft_limits.max_width = 100;
    cfg.soft_limits.max_height = 100;
    VideoPlayer *p = make_auto(&sh, nullptr, &cfg);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    fake_vendor()->play_mode = FAKE_PLAY_ERROR_INFO;
    CHECK_EQ(video_player_play(p), -1);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_ERROR);
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_VIDEO_CODEC);
    CHECK(saw_reason(VIDEO_REASON_VIDEO_CODEC));
    CHECK(saw_state(VIDEO_STATE_ERROR));
    video_player_destroy(p);
}

void test_prefer_hw_never_falls_back()
{
    Shared sh;
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    cfg.prefer = VIDEO_PREFER_HW;
    cfg.hw_start_timeout_ms = 400;
    cfg.hw_settle_ms = 60;
    VideoPlayer *p = make_auto(&sh, nullptr, &cfg);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    fake_vendor()->play_mode = FAKE_PLAY_ERROR_STATE;
    CHECK_EQ(video_player_play(p), -1);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_ERROR);
    video_player_destroy(p);
}

void test_hw_success_reports_later_errors()
{
    Shared sh;
    VideoPlayer *p = make_auto(&sh, nullptr, nullptr);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    fake_vendor_emit_info(2, 65535);
    CHECK(saw_reason(VIDEO_REASON_AUDIO_DATA));
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    video_player_destroy(p);
}

void test_unprobeable_file_has_no_fallback()
{
    Shared sh;
    VideoPlayer *p = make_auto(&sh, nullptr, nullptr);
    CHECK_EQ(video_player_open(p, "/nonexistent/x.mp4"), 0);
    fake_vendor()->play_mode = FAKE_PLAY_ERROR_STATE;
    CHECK_EQ(video_player_play(p), -1);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_ERROR);
    video_player_destroy(p);
}

void test_fallback_on_video_error_during_start()
{
    Shared sh;
    VideoPlayer *p = make_auto(&sh, nullptr, nullptr);
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    fake_vendor()->video_err_after_ms = 40;
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_SOFT);
    CHECK(sh.reasons.empty());
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 4000));
    CHECK(frame_count() >= 20);
    video_player_destroy(p);
}

void test_fallback_when_hw_unavailable()
{
    Shared sh;
    VideoPlayer *p = make_auto(&sh, nullptr, nullptr);
    fake_vendor()->setup_ok = 0;
    CHECK_EQ(video_player_open(p, sample("h264_aac_640x360.mp4").c_str()), 0);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_SOFT);
    CHECK_EQ(video_player_play(p), 0);
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 4000));
    CHECK(sh.reasons.empty());
    video_player_destroy(p);
}

VideoPlayer *start_hw_long(Shared *sh, const std::string &path)
{
    setenv("HCN_VIDEO_FALLBACK_MS", "150", 1);
    VideoPlayer *p = make_auto(sh, nullptr, nullptr);
    unsetenv("HCN_VIDEO_FALLBACK_MS");
    g_probe = p;
    CHECK_EQ(video_player_open(p, path.c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    return p;
}

bool wait_backend(VideoPlayer *p, VideoBackend b, int timeout_ms)
{
    long long end = mono_ms() + timeout_ms;
    while (mono_ms() < end) {
        if (video_player_get_backend(p) == b) return true;
        SLEEP_MS(10);
    }
    return video_player_get_backend(p) == b;
}

void test_hw_error_during_playback_continues_in_software()
{
    Shared sh;
    VideoPlayer *p = start_hw_long(&sh, sample("long_h264_aac.mp4"));
    SLEEP_MS(1300);
    int before = video_player_get_position_ms(p);
    CHECK(before >= 1100);
    fake_vendor_emit_state(3);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_PLAYING);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    CHECK(wait_backend(p, VIDEO_BACKEND_SOFT, 1500));
    CHECK(wait_state(p, VIDEO_STATE_PLAYING, 1000));
    CHECK(!saw_state(VIDEO_STATE_ERROR));
    CHECK(sh.reasons.empty());
    CHECK(fake_vendor()->stop_calls >= 1);
    SLEEP_MS(300);
    {
        std::lock_guard<std::mutex> g(sh.m);
        CHECK(!sh.pts.empty());
        if (!sh.pts.empty()) CHECK(sh.pts.front() >= before - 200);
    }
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 4000));
    g_probe = nullptr;
    video_player_destroy(p);
}

void test_hw_video_reason_during_playback_continues_in_software()
{
    Shared sh;
    VideoPlayer *p = start_hw_long(&sh, sample("long_h264_aac.mp4"));
    SLEEP_MS(200);
    fake_vendor_emit_info(1, 4);
    CHECK(wait_backend(p, VIDEO_BACKEND_SOFT, 1500));
    CHECK(wait_state(p, VIDEO_STATE_PLAYING, 1000));
    CHECK(!saw_reason(VIDEO_REASON_VIDEO_DATA));
    CHECK(!saw_state(VIDEO_STATE_ERROR));
    SLEEP_MS(300);
    CHECK(frame_count() > 3);
    g_probe = nullptr;
    video_player_destroy(p);
}

void test_hw_error_while_paused_stays_paused_in_software()
{
    Shared sh;
    VideoPlayer *p = start_hw_long(&sh, sample("long_h264_aac.mp4"));
    SLEEP_MS(1200);
    CHECK_EQ(video_player_pause(p), 0);
    CHECK(wait_state(p, VIDEO_STATE_PAUSED, 500));
    int before = video_player_get_position_ms(p);
    fake_vendor_emit_state(3);
    CHECK(wait_backend(p, VIDEO_BACKEND_SOFT, 1500));
    CHECK(wait_state(p, VIDEO_STATE_PAUSED, 1000));
    SLEEP_MS(300);
    size_t frozen = frame_count();
    SLEEP_MS(400);
    CHECK(frame_count() <= frozen + 1);
    int now = video_player_get_position_ms(p);
    CHECK(now >= before - 200 && now <= before + 400);
    CHECK_EQ(video_player_resume(p), 0);
    CHECK(wait_state(p, VIDEO_STATE_PLAYING, 500));
    CHECK(wait_state(p, VIDEO_STATE_ENDED, 4000));
    g_probe = nullptr;
    video_player_destroy(p);
}

void test_hw_error_after_the_file_is_gone_reports_the_error()
{
    Shared sh;
    std::string tmp = "/tmp/vp_gone_" + std::to_string(getpid()) + ".mp4";
    std::string cmd = "cp '" + sample("long_h264_aac.mp4") + "' " + tmp;
    CHECK_EQ(system(cmd.c_str()), 0);
    VideoPlayer *p = start_hw_long(&sh, tmp);
    SLEEP_MS(200);
    unlink(tmp.c_str());
    fake_vendor_emit_error(1, 0);
    CHECK(wait_state(p, VIDEO_STATE_ERROR, 1500));
    CHECK_EQ(video_player_get_reason(p), VIDEO_REASON_SERVER_DIED);
    CHECK(video_player_get_backend(p) != VIDEO_BACKEND_SOFT);
    CHECK_EQ(frame_count(), (size_t)0);
    g_probe = nullptr;
    video_player_destroy(p);
}

void test_stop_cancels_a_pending_switch()
{
    Shared sh;
    VideoPlayer *p = start_hw_long(&sh, sample("long_h264_aac.mp4"));
    SLEEP_MS(200);
    fake_vendor_emit_state(3);
    CHECK_EQ(video_player_stop(p), 0);
    SLEEP_MS(500);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_STOPPED);
    CHECK(video_player_get_backend(p) != VIDEO_BACKEND_SOFT);
    CHECK_EQ(frame_count(), (size_t)0);
    g_probe = nullptr;
    video_player_destroy(p);
}

void test_destroy_with_a_pending_switch()
{
    Shared sh;
    VideoPlayer *p = start_hw_long(&sh, sample("long_h264_aac.mp4"));
    SLEEP_MS(100);
    fake_vendor_emit_state(3);
    g_probe = nullptr;
    video_player_destroy(p);
    CHECK_EQ(frame_count(), (size_t)0);
}

void test_hw_error_without_software_fallback_is_reported()
{
    Shared sh;
    VideoPlayerConfig cfg;
    video_player_config_default(&cfg);
    cfg.prefer = VIDEO_PREFER_AUTO;
    cfg.hw_start_timeout_ms = 400;
    cfg.hw_settle_ms = 60;
    cfg.soft_limits.max_width = 100;
    cfg.soft_limits.max_height = 100;
    VideoPlayer *p = make_auto(&sh, nullptr, &cfg);
    CHECK_EQ(video_player_open(p, sample("long_h264_aac.mp4").c_str()), 0);
    CHECK_EQ(video_player_play(p), 0);
    fake_vendor_emit_state(3);
    CHECK_EQ(video_player_get_state(p), VIDEO_STATE_ERROR);
    CHECK_EQ(video_player_get_backend(p), VIDEO_BACKEND_HW);
    video_player_destroy(p);
}

}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: test_soft <sample_dir>\n");
        return 2;
    }
    g_dir = argv[1];
    g_filter = argc > 2 ? argv[2] : "";
    if (want("test_play_to_end")) test_play_to_end();
    if (want("test_pause_resume")) test_pause_resume();
    if (want("test_seek")) test_seek();
    if (want("test_seek_while_paused")) test_seek_while_paused();
    if (want("test_no_audio_track")) test_no_audio_track();
    if (want("test_unlisted_audio_codec")) test_unlisted_audio_codec_plays_the_picture_without_sound();
    if (want("test_scaling_and_formats")) test_scaling_and_formats();
    if (want("test_slow_consumer_drops")) test_slow_consumer_drops();
    if (want("test_decode_slower_than_realtime_keeps_showing_frames")) test_decode_slower_than_realtime_keeps_showing_frames();
    if (want("test_clock_starts_with_the_first_frame")) test_clock_starts_with_the_first_frame();
    if (want("test_stats_report_the_pipeline")) test_stats_report_the_pipeline();
    if (want("test_slow_decode_degrades_and_recovers")) test_slow_decode_degrades_and_recovers();
    if (want("test_large_video")) test_large_video_starts_in_fast_mode();
    if (want("test_decoder_threads")) test_decoder_threads_run_at_lower_priority();
    if (want("test_surface_sink")) test_surface_sink_is_refused();
    if (want("test_failures")) test_failures();
    if (want("test_destroy_during_play_and_replay")) test_destroy_during_play_and_replay();
    if (want("test_fallback_on_play_error")) test_fallback_on_play_error();
    if (want("test_fallback_on_open_failure")) test_fallback_on_open_failure();
    if (want("test_no_fallback_when_soft_cannot_play")) test_no_fallback_when_soft_cannot_play();
    if (want("test_prefer_hw_never_falls_back")) test_prefer_hw_never_falls_back();
    if (want("test_hw_success_reports_later_errors")) test_hw_success_reports_later_errors();
    if (want("test_unprobeable_file_has_no_fallback")) test_unprobeable_file_has_no_fallback();
    if (want("test_fallback_on_video_error_during_start")) test_fallback_on_video_error_during_start();
    if (want("test_fallback_when_hw_unavailable")) test_fallback_when_hw_unavailable();
    if (want("test_hw_error_during_playback")) test_hw_error_during_playback_continues_in_software();
    if (want("test_hw_video_reason_during_playback")) test_hw_video_reason_during_playback_continues_in_software();
    if (want("test_hw_error_while_paused")) test_hw_error_while_paused_stays_paused_in_software();
    if (want("test_hw_error_after_the_file_is_gone")) test_hw_error_after_the_file_is_gone_reports_the_error();
    if (want("test_stop_cancels_a_pending_switch")) test_stop_cancels_a_pending_switch();
    if (want("test_destroy_with_a_pending_switch")) test_destroy_with_a_pending_switch();
    if (want("test_hw_error_without_software_fallback")) test_hw_error_without_software_fallback_is_reported();
    REPORT();
}
