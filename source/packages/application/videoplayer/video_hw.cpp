#include <stdio.h>
#include <stdlib.h>
#include <condition_variable>
#include <mutex>
#include <new>
#include <string>
#include <string.h>
#include <thread>
#include <time.h>

#include "atcmediaplayer.h"
#include "video_backend.h"

namespace {

const long long kSeekCompleteWaitMs = 3000;
const long long kSwitchGraceMs = 1500;

long long mono_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

class HwBackend : public PlayBackend {
public:
    HwBackend(const BackendSink &sink, int start_timeout_ms, int settle_ms)
        : sink_(sink), start_timeout_ms_(start_timeout_ms), settle_ms_(settle_ms),
          player_(nullptr), cur_(VIDEO_STATE_IDLE), base_ms_(0), anchor_ms_(0), dur_ms_(0),
          seek_until_(0), ignore_stopped_until_(0), playing_seen_(false), error_seen_(false),
          seek_unsupported_(false), user_stopping_(false), starting_(false), video_fail_(false),
          video_fail_reason_(VIDEO_REASON_NONE), video_fail_detail_(0)
    {
    }

    bool init()
    {
        player_ = new (std::nothrow) MediaPlayer();
        if (!player_) return false;
        if (!player_->setup()) {
            delete player_;
            player_ = nullptr;
            return false;
        }
        player_->setStateCallback(&HwBackend::state_tramp, this);
        player_->setInfoCallback(&HwBackend::info_tramp, this);
        player_->setErrorCallback(&HwBackend::error_tramp, this);
        return true;
    }

    ~HwBackend() override
    {
        if (!player_) return;
        std::lock_guard<std::mutex> ipc(ipc_);
        player_->stop();
        player_->reset();
        delete player_;
        player_ = nullptr;
    }

    bool open(const std::string &path, IAtcSurface *surface) override
    {
        std::lock_guard<std::mutex> ipc(ipc_);
        {
            std::lock_guard<std::mutex> g(mtx_);
            cur_ = VIDEO_STATE_READY;
            clock_reset();
            dur_ms_ = 0;
            seek_unsupported_ = false;
            user_stopping_ = false;
            playing_seen_ = false;
            error_seen_ = false;
            starting_ = false;
            video_fail_ = false;
            video_fail_reason_ = VIDEO_REASON_NONE;
            video_fail_detail_ = 0;
        }
        int surface_failed = 0;
        bool ok = open_uri(path, surface, &surface_failed);
        if (!ok) {
            emit_reason(surface_failed ? VIDEO_REASON_SURFACE : VIDEO_REASON_OPEN_FAILED, 0);
            return false;
        }
        long long us = (long long)player_->getDuration();
        std::lock_guard<std::mutex> g(mtx_);
        dur_ms_ = us > 0 ? us / 1000 : 0;
        return true;
    }

    bool play() override
    {
        std::lock_guard<std::mutex> ipc(ipc_);
        {
            std::lock_guard<std::mutex> g(mtx_);
            playing_seen_ = false;
            error_seen_ = false;
            user_stopping_ = false;
            ignore_stopped_until_ = mono_ms() + kSwitchGraceMs;
            clock_reset();
            starting_ = true;
        }
        long long irq_before = vdec_irq_count();
        player_->play();
        std::unique_lock<std::mutex> lk(mtx_);
        cv_.wait_for(lk, std::chrono::milliseconds(start_timeout_ms_),
                     [this] { return playing_seen_ || error_seen_; });
        if (error_seen_) {
            starting_ = false;
            return fail_start(lk);
        }
        if (!playing_seen_) {
            starting_ = false;
            lk.unlock();
            emit_reason(VIDEO_REASON_BACKEND_UNAVAILABLE, 0);
            return false;
        }
        cv_.wait_for(lk, std::chrono::milliseconds(settle_ms_), [this] { return error_seen_; });
        starting_ = false;
        if (error_seen_ || video_fail_) return fail_start(lk);
        if (irq_before >= 0) {
            lk.unlock();
            bool working = decoder_is_working(irq_before);
            lk.lock();
            if (!working && !error_seen_ && !video_fail_) {
                video_fail_ = true;
                video_fail_reason_ = VIDEO_REASON_DECODER_ERROR;
                video_fail_detail_ = 0;
            }
            if (error_seen_ || video_fail_) return fail_start(lk);
        }
        bool need_dur = dur_ms_ == 0;
        lk.unlock();
        if (need_dur) {
            long long us = (long long)player_->getDuration();
            std::lock_guard<std::mutex> g(mtx_);
            if (us > 0) dur_ms_ = us / 1000;
        }
        return true;
    }

    bool fail_start(std::unique_lock<std::mutex> &lk)
    {
        VideoReason r = video_fail_reason_;
        int d = video_fail_detail_;
        bool had = video_fail_;
        lk.unlock();
        if (had) sink_.on_reason(sink_.user, r, d);
        return false;
    }

    bool pause() override
    {
        std::lock_guard<std::mutex> ipc(ipc_);
        player_->pause();
        return transition(VIDEO_STATE_PLAYING, VIDEO_STATE_PAUSED);
    }

    bool resume() override
    {
        std::lock_guard<std::mutex> ipc(ipc_);
        player_->resume();
        return transition(VIDEO_STATE_PAUSED, VIDEO_STATE_PLAYING);
    }

    void stop() override
    {
        std::lock_guard<std::mutex> ipc(ipc_);
        {
            std::lock_guard<std::mutex> g(mtx_);
            user_stopping_ = true;
        }
        player_->stop();
        player_->reset();
        {
            std::lock_guard<std::mutex> g(mtx_);
            clock_reset();
            cur_ = VIDEO_STATE_STOPPED;
        }
        sink_.on_state(sink_.user, VIDEO_STATE_STOPPED);
    }

    int seek(int position_ms) override
    {
        std::lock_guard<std::mutex> ipc(ipc_);
        {
            std::lock_guard<std::mutex> g(mtx_);
            if (seek_unsupported_) return -1;
            if (position_ms < 0) position_ms = 0;
            if (dur_ms_ > 0 && position_ms > dur_ms_) position_ms = (int)dur_ms_;
            base_ms_ = position_ms;
            anchor_ms_ = 0;
            seek_until_ = mono_ms() + kSeekCompleteWaitMs;
        }
        player_->seek((double)position_ms);
        return 0;
    }

    int position_ms() override
    {
        std::lock_guard<std::mutex> g(mtx_);
        if (seek_until_ && mono_ms() >= seek_until_) {
            seek_until_ = 0;
            if (cur_ == VIDEO_STATE_PLAYING) clock_start(base_ms_);
        }
        return clock_pos();
    }

    int last_position_ms() override
    {
        std::lock_guard<std::mutex> g(mtx_);
        int now = clock_pos();
        return now > 0 ? now : lost_pos_;
    }

    int duration_ms() override
    {
        std::lock_guard<std::mutex> g(mtx_);
        return (int)dur_ms_;
    }

    void set_duration_hint(int duration_ms) override
    {
        std::lock_guard<std::mutex> g(mtx_);
        if (duration_ms > 0 && duration_ms > dur_ms_ + 250) dur_ms_ = duration_ms;
    }

private:
    bool open_uri(const std::string &path, IAtcSurface *surface, int *surface_failed)
    {
        player_->reset();
        if (surface && !player_->setVideoSurface(surface)) {
            *surface_failed = 1;
            return false;
        }
        if (player_->openUri(path.c_str())) return true;
        player_->reset();
        if (surface && !player_->setVideoSurface(surface)) {
            *surface_failed = 1;
            return false;
        }
        return player_->openUri(("file://" + path).c_str());
    }

    bool transition(VideoState from, VideoState to)
    {
        {
            std::lock_guard<std::mutex> g(mtx_);
            if (cur_ != from) return true;
            if (to == VIDEO_STATE_PAUSED) {
                clock_freeze();
            } else if (!seek_until_) {
                clock_start(base_ms_);
            }
            cur_ = to;
        }
        sink_.on_state(sink_.user, to);
        return true;
    }

    int clock_pos() const
    {
        long long v = base_ms_;
        if (anchor_ms_) v += mono_ms() - anchor_ms_;
        if (dur_ms_ > 0 && v > dur_ms_) v = dur_ms_;
        return (int)v;
    }

    void clock_start(long long base)
    {
        lost_pos_ = 0;
        base_ms_ = base;
        anchor_ms_ = mono_ms();
    }

    void clock_freeze()
    {
        base_ms_ = clock_pos();
        anchor_ms_ = 0;
    }

    void clock_reset()
    {
        base_ms_ = 0;
        anchor_ms_ = 0;
        seek_until_ = 0;
    }

    void emit_reason(VideoReason r, int detail)
    {
        {
            std::lock_guard<std::mutex> g(mtx_);
            error_seen_ = true;
        }
        cv_.notify_all();
        sink_.on_reason(sink_.user, r, detail);
    }

    long long vdec_irq_count() const
    {
        FILE *f = fopen(irq_path_.c_str(), "r");
        char line[512];
        long long total = -1;
        if (!f) return -1;
        while (fgets(line, sizeof(line), f)) {
            if (!strstr(line, "vdec")) continue;
            char *p = strchr(line, ':');
            long long sum = 0;
            if (!p) continue;
            p++;
            for (;;) {
                while (*p == ' ' || *p == '\t') p++;
                if (*p < '0' || *p > '9') break;
                sum += strtoll(p, &p, 10);
            }
            total = (total < 0 ? 0 : total) + sum;
        }
        fclose(f);
        return total;
    }

    bool decoder_is_working(long long before)
    {
        long long end = mono_ms() + irq_wait_ms_;
        for (;;) {
            if (vdec_irq_count() > before) return true;
            {
                std::lock_guard<std::mutex> g(mtx_);
                if (error_seen_ || video_fail_) return true;
            }
            if (mono_ms() >= end) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
    }

    void trace(const char *what, int a, int b)
    {
        if (!trace_) return;
        fprintf(stderr, "HW t=%lld %s %d %d\n", mono_ms() - trace_t0_, what, a, b);
    }

    void on_state(int s)
    {
        trace("state", s, 0);
        VideoState ev = VIDEO_STATE_IDLE;
        {
            std::lock_guard<std::mutex> g(mtx_);
            switch (s) {
            case MediaPlayer::PlayingState:
                playing_seen_ = true;
                ignore_stopped_until_ = 0;
                if (!anchor_ms_ && !seek_until_) anchor_ms_ = mono_ms();
                ev = VIDEO_STATE_PLAYING;
                break;
            case MediaPlayer::PausedState:
                clock_freeze();
                ev = VIDEO_STATE_PAUSED;
                break;
            case MediaPlayer::StoppedState:
                if (ignore_stopped_until_ && mono_ms() < ignore_stopped_until_) return;
                clock_reset();
                if (user_stopping_) {
                    ev = VIDEO_STATE_STOPPED;
                } else if (!playing_seen_) {
                    lost_pos_ = clock_pos();
                    error_seen_ = true;
                    ev = VIDEO_STATE_ERROR;
                } else {
                    ev = VIDEO_STATE_ENDED;
                }
                break;
            case MediaPlayer::ErrorState:
                error_seen_ = true;
                lost_pos_ = clock_pos();
                clock_reset();
                ev = VIDEO_STATE_ERROR;
                break;
            default:
                return;
            }
            cur_ = ev;
        }
        cv_.notify_all();
        sink_.on_state(sink_.user, ev);
    }

    void on_info(int type, int extra)
    {
        trace("info", type, extra);
        if (type == VENDOR_INFO_SEEK_COMPLETE) {
            std::lock_guard<std::mutex> g(mtx_);
            if (seek_until_) {
                seek_until_ = 0;
                if (cur_ == VIDEO_STATE_PLAYING) clock_start(base_ms_);
            }
            return;
        }
        int detail = 0;
        VideoReason r = video_reason_from_info(type, extra, &detail);
        if (r == VIDEO_REASON_NONE) return;
        if (r == VIDEO_REASON_SEEK_UNSUPPORTED) {
            std::lock_guard<std::mutex> g(mtx_);
            seek_unsupported_ = true;
        }
        if (is_video_reason(r)) {
            {
                std::lock_guard<std::mutex> g(mtx_);
                if (!video_fail_) {
                    video_fail_ = true;
                    video_fail_reason_ = r;
                    video_fail_detail_ = detail;
                }
                if (starting_) error_seen_ = true;
            }
            cv_.notify_all();
            if (starting_for_report()) return;
        }
        sink_.on_reason(sink_.user, r, detail);
    }

    void on_error(int type, int extra)
    {
        int detail = 0;
        VideoReason r = video_reason_from_error(type, extra, &detail);
        {
            std::lock_guard<std::mutex> g(mtx_);
            error_seen_ = true;
        }
        cv_.notify_all();
        sink_.on_reason(sink_.user, r, detail);
    }

    static bool is_video_reason(VideoReason r)
    {
        return (r >= VIDEO_REASON_VIDEO_RESOLUTION && r <= VIDEO_REASON_VIDEO_PARSER) ||
               r == VIDEO_REASON_VIDEO_DATA;
    }

    bool starting_for_report()
    {
        std::lock_guard<std::mutex> g(mtx_);
        return starting_;
    }

    static void state_tramp(int s, void *u) { static_cast<HwBackend *>(u)->on_state(s); }
    static void info_tramp(int t, int e, void *u) { static_cast<HwBackend *>(u)->on_info(t, e); }
    static void error_tramp(int t, int e, void *u) { static_cast<HwBackend *>(u)->on_error(t, e); }

    BackendSink sink_;
    int start_timeout_ms_;
    int settle_ms_;
    MediaPlayer *player_;
    std::mutex ipc_;
    std::mutex mtx_;
    std::condition_variable cv_;
    VideoState cur_;
    long long base_ms_;
    long long anchor_ms_;
    long long dur_ms_;
    long long seek_until_;
    long long ignore_stopped_until_;
    int lost_pos_ = 0;
    bool playing_seen_;
    bool error_seen_;
    bool seek_unsupported_;
    bool user_stopping_;
    bool starting_;
    bool trace_ = getenv("HCN_VIDEO_TRACE") != nullptr;
    std::string irq_path_ = getenv("HCN_VIDEO_IRQ_FILE") ? getenv("HCN_VIDEO_IRQ_FILE") : "/proc/interrupts";
    int irq_wait_ms_ = getenv("HCN_VIDEO_IRQ_WAIT_MS") ? atoi(getenv("HCN_VIDEO_IRQ_WAIT_MS")) : 2000;
    long long trace_t0_ = mono_ms();
    bool video_fail_;
    VideoReason video_fail_reason_;
    int video_fail_detail_;
};

}

PlayBackend *video_hw_create(const BackendSink &sink, int start_timeout_ms, int settle_ms)
{
    HwBackend *b = new (std::nothrow) HwBackend(sink, start_timeout_ms, settle_ms);
    if (!b) return nullptr;
    if (!b->init()) {
        delete b;
        return nullptr;
    }
    return b;
}
