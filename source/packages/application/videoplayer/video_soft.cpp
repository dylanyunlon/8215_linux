#include <errno.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <new>
#include <string.h>
#include <string>
#include <thread>
#include <time.h>
#include <vector>

#include "video_backend.h"

#ifndef HCN_VIDEO_SOFT

PlayBackend *video_soft_create(const BackendSink &sink, const SoftOptions &opts)
{
    (void)sink;
    (void)opts;
    return nullptr;
}

int video_soft_available(void) { return 0; }

#else

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include "video_convert.h"

#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "video_ffcompat.h"

namespace {

const size_t kVideoQueueBytes = 4u * 1024 * 1024;
const size_t kAudioQueueBytes = 1u * 1024 * 1024;
const int kLateDropMs = 90;
const int kMaxStallMs = 250;
const int kMaxDecodeErrors = 40;
const int kAudioMaxRate = 48000;

long long mono_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

long long mono_us()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

struct Item {
    AVPacket *pkt;
    bool flush;
    bool eos;
    long long target_ms;
    size_t size;
    int serial;
};

class PacketQueue {
public:
    explicit PacketQueue(size_t limit) : bytes_(0), limit_(limit), aborted_(false) {}

    ~PacketQueue() { clear(); }

    bool push(Item it)
    {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait(lk, [this, &it] { return aborted_ || bytes_ < limit_ || it.flush || it.eos; });
        if (aborted_) {
            if (it.pkt) av_packet_free(&it.pkt);
            return false;
        }
        bytes_ += it.size;
        q_.push_back(it);
        cv_.notify_all();
        return true;
    }

    bool pop(Item *out, int timeout_ms)
    {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms), [this] { return aborted_ || !q_.empty(); });
        if (aborted_ || q_.empty()) return false;
        *out = q_.front();
        q_.pop_front();
        bytes_ -= out->size;
        cv_.notify_all();
        return true;
    }

    void flush()
    {
        std::lock_guard<std::mutex> lk(m_);
        drop_locked();
        cv_.notify_all();
    }

    void abort()
    {
        std::lock_guard<std::mutex> lk(m_);
        aborted_ = true;
        drop_locked();
        cv_.notify_all();
    }

    void reset()
    {
        std::lock_guard<std::mutex> lk(m_);
        drop_locked();
        aborted_ = false;
    }

    bool aborted()
    {
        std::lock_guard<std::mutex> lk(m_);
        return aborted_;
    }

private:
    void clear()
    {
        std::lock_guard<std::mutex> lk(m_);
        drop_locked();
    }

    void drop_locked()
    {
        for (auto &it : q_)
            if (it.pkt) av_packet_free(&it.pkt);
        q_.clear();
        bytes_ = 0;
    }

    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Item> q_;
    size_t bytes_;
    size_t limit_;
    bool aborted_;
};

AVPixelFormat frame_pix_to_av(int fmt)
{
    if (fmt == VIDEO_PIX_RGB565) return AV_PIX_FMT_RGB565LE;
    if (fmt == VIDEO_PIX_BGRA) return AV_PIX_FMT_BGRA;
    return AV_PIX_FMT_NONE;
}

namespace {

const int kDecodeNice = 5;
const int kVideoThreadNice = 3;

class NiceGuard {
public:
    explicit NiceGuard(int add) : tid_((pid_t)syscall(SYS_gettid)), old_(0), on_(false)
    {
        errno = 0;
        old_ = getpriority(PRIO_PROCESS, (id_t)tid_);
        if (errno == 0) on_ = setpriority(PRIO_PROCESS, (id_t)tid_, old_ + add) == 0;
    }
    ~NiceGuard()
    {
        if (on_) setpriority(PRIO_PROCESS, (id_t)tid_, old_);
    }

private:
    pid_t tid_;
    int old_;
    bool on_;
};

void lower_this_thread(int add)
{
    pid_t tid = (pid_t)syscall(SYS_gettid);
    errno = 0;
    int old = getpriority(PRIO_PROCESS, (id_t)tid);
    if (errno == 0) setpriority(PRIO_PROCESS, (id_t)tid, old + add);
}

}

class SoftBackend : public PlayBackend {
public:
    SoftBackend(const BackendSink &sink, const SoftOptions &opts)
        : sink_(sink), opts_(opts), fc_(nullptr), vctx_(nullptr), actx_(nullptr), vidx_(-1), aidx_(-1),
          vq_(kVideoQueueBytes), aq_(kAudioQueueBytes), surface_(nullptr), audio_(nullptr),
          sws_(nullptr), swr_(nullptr), out_w_(0), out_h_(0), out_fmt_(AV_PIX_FMT_NONE),
          out_mem_(nullptr), dur_ms_(0), start_ms_(0), opened_(false), started_(false),
          abort_(false), paused_(false), eof_(false), v_done_(true), a_done_(true), first_frame_(false),
          error_(false), seek_pending_(false), seek_target_(0), serial_(0), drop_until_(-1),
          ref_pos_(0), ref_time_(0), running_(false), dropped_(0), audio_rate_(0), audio_ok_(false),
          finished_(false)
    {
        memset(out_data_, 0, sizeof(out_data_));
        memset(out_linesize_, 0, sizeof(out_linesize_));
    }

    ~SoftBackend() override { shutdown(); }

    bool open(const std::string &path, IAtcSurface *surface) override
    {
        shutdown();
        av_log_set_level(AV_LOG_QUIET);
        surface_ = surface;
#if LIBAVFORMAT_VERSION_INT < AV_VERSION_INT(58, 9, 100)
        av_register_all();
#endif
        if (avformat_open_input(&fc_, path.c_str(), nullptr, nullptr) < 0) {
            fc_ = nullptr;
            sink_.on_reason(sink_.user, VIDEO_REASON_OPEN_FAILED, 0);
            return false;
        }
        avformat_find_stream_info(fc_, nullptr);
        for (unsigned i = 0; i < fc_->nb_streams; i++) {
            AVCodecParameters *cp = fc_->streams[i]->codecpar;
            if (cp->codec_type == AVMEDIA_TYPE_VIDEO && vidx_ < 0 &&
                !(fc_->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC))
                vidx_ = (int)i;
            else if (cp->codec_type == AVMEDIA_TYPE_AUDIO && aidx_ < 0)
                aidx_ = (int)i;
        }
        if (vidx_ < 0) return fail(VIDEO_REASON_NO_VIDEO_STREAM);
        if (!open_video()) return false;
        if (aidx_ >= 0 && !open_audio_decoder()) aidx_ = -1;
        if (!setup_output()) return false;

        long long start = fc_->start_time != AV_NOPTS_VALUE ? fc_->start_time : 0;
        start_ms_ = start / (AV_TIME_BASE / 1000);
        dur_ms_ = fc_->duration > 0 ? fc_->duration / (AV_TIME_BASE / 1000) : 0;
        opened_ = true;
        return true;
    }

    bool play() override
    {
        if (!opened_) return false;
        if (started_) return true;
        started_ = true;
        abort_ = false;
        vq_.reset();
        aq_.reset();
        {
            std::lock_guard<std::mutex> g(cm_);
            ref_pos_ = 0;
            ref_time_ = mono_ms();
            running_ = false;
        }
        if (start_pos_ > 0) {
            {
                std::lock_guard<std::mutex> g(cm_);
                ref_pos_ = start_pos_;
            }
            std::lock_guard<std::mutex> g(sm_);
            seek_target_ = start_pos_;
            seek_pending_ = true;
            serial_++;
        }
        start_pos_ = 0;
        clock_started_ = false;
        base_level_ = (opts_.fast_pixels > 0 && vctx_ && (long long)vctx_->width * vctx_->height > opts_.fast_pixels) ? 1 : 0;
        level_ = base_level_;
        if (vctx_) apply_level();
        v_done_ = false;
        a_done_ = aidx_ < 0;
        if (aidx_ >= 0) {
            audio_ = opts_.audio_factory ? opts_.audio_factory(opts_.audio_device) : nullptr;
            audio_ok_ = audio_ && audio_->open(audio_rate_, 2);
            if (!audio_ok_) {
                delete audio_;
                audio_ = nullptr;
                sink_.on_reason(sink_.user, VIDEO_REASON_AUDIO_DEVICE, 0);
            }
        }
        demux_ = std::thread(&SoftBackend::demux_loop, this);
        vthread_ = std::thread(&SoftBackend::video_loop, this);
        if (aidx_ >= 0) athread_ = std::thread(&SoftBackend::audio_loop, this);

        std::unique_lock<std::mutex> lk(ev_m_);
        ev_cv_.wait_for(lk, std::chrono::milliseconds(opts_.start_timeout_ms),
                        [this] { return first_frame_.load() || error_.load(); });
        if (error_ || !first_frame_) {
            lk.unlock();
            if (!error_) sink_.on_reason(sink_.user, VIDEO_REASON_DECODER_ERROR, 0);
            stop_threads();
            return false;
        }
        return true;
    }

    bool pause() override
    {
        {
            std::lock_guard<std::mutex> g(cm_);
            if (!running_) return true;
            ref_pos_ = pos_locked();
            running_ = false;
        }
        paused_ = true;
        if (audio_) audio_->pause(true);
        ctl_cv_.notify_all();
        sink_.on_state(sink_.user, VIDEO_STATE_PAUSED);
        return true;
    }

    bool resume() override
    {
        {
            std::lock_guard<std::mutex> g(cm_);
            if (running_ || finished_) return true;
            ref_time_ = mono_ms();
            running_ = true;
        }
        if (audio_) audio_->pause(false);
        paused_ = false;
        ctl_cv_.notify_all();
        sink_.on_state(sink_.user, VIDEO_STATE_PLAYING);
        return true;
    }

    void stop() override
    {
        stop_threads();
        {
            std::lock_guard<std::mutex> g(cm_);
            running_ = false;
            ref_pos_ = 0;
        }
        sink_.on_state(sink_.user, VIDEO_STATE_STOPPED);
    }

    int seek(int position_ms) override
    {
        if (!fc_) return -1;
        if (position_ms < 0) position_ms = 0;
        if (dur_ms_ > 0 && position_ms > dur_ms_) position_ms = (int)dur_ms_;
        if (!started_) {
            if (!opened_) return -1;
            start_pos_ = position_ms;
            return 0;
        }
        {
            std::lock_guard<std::mutex> g(cm_);
            ref_pos_ = position_ms;
            ref_time_ = mono_ms();
            finished_ = false;
        }
        {
            std::lock_guard<std::mutex> g(sm_);
            seek_target_ = position_ms;
            seek_pending_ = true;
            serial_++;
        }
        demux_cv_.notify_all();
        vq_.flush();
        aq_.flush();
        ctl_cv_.notify_all();
        return 0;
    }

    int position_ms() override
    {
        std::lock_guard<std::mutex> g(cm_);
        long long v = pos_locked();
        if (dur_ms_ > 0 && v > dur_ms_) v = dur_ms_;
        return (int)v;
    }

    int duration_ms() override { return (int)dur_ms_; }

    void set_audio_device(const std::string &device) override { opts_.audio_device = device; }

private:
    bool fail(VideoReason r)
    {
        sink_.on_reason(sink_.user, r, 0);
        return false;
    }

    long long pos_locked() const
    {
        return running_ ? ref_pos_ + (mono_ms() - ref_time_) : ref_pos_;
    }

    bool open_video()
    {
        AVStream *st = fc_->streams[vidx_];
        const AVCodec *codec = avcodec_find_decoder(st->codecpar->codec_id);
        if (!codec) return fail(VIDEO_REASON_VIDEO_CODEC);
        vctx_ = avcodec_alloc_context3(codec);
        if (!vctx_) return fail(VIDEO_REASON_DECODER_ERROR);
        avcodec_parameters_to_context(vctx_, st->codecpar);
        vctx_->thread_count = 2;
        vctx_->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
        int open_rc;
        {
            NiceGuard guard(kDecodeNice);
            open_rc = avcodec_open2(vctx_, codec, nullptr);
        }
        if (open_rc < 0) return fail(VIDEO_REASON_VIDEO_CODEC);
        return true;
    }

    bool open_audio_decoder()
    {
        AVStream *st = fc_->streams[aidx_];
        const AVCodec *codec = avcodec_find_decoder(st->codecpar->codec_id);
        if (!codec || !video_codec_listed(opts_.audio_codecs.c_str(), avcodec_get_name(st->codecpar->codec_id))) {
            sink_.on_reason(sink_.user, VIDEO_REASON_AUDIO_CODEC, 0);
            return false;
        }
        actx_ = avcodec_alloc_context3(codec);
        if (!actx_) return false;
        avcodec_parameters_to_context(actx_, st->codecpar);
        if (avcodec_open2(actx_, codec, nullptr) < 0) {
            avcodec_free_context(&actx_);
            sink_.on_reason(sink_.user, VIDEO_REASON_AUDIO_CODEC, 0);
            return false;
        }
        int rate = actx_->sample_rate > 0 ? actx_->sample_rate : 44100;
        audio_rate_ = rate > kAudioMaxRate ? kAudioMaxRate : rate;
        if (!make_swr()) {
            avcodec_free_context(&actx_);
            sink_.on_reason(sink_.user, VIDEO_REASON_AUDIO_PARSER, 0);
            return false;
        }
        return true;
    }

    bool make_swr()
    {
#ifdef HCN_FF_NEW_CHLAYOUT
        AVChannelLayout out_layout;
        av_channel_layout_default(&out_layout, 2);
        AVChannelLayout in_layout;
        if (actx_->ch_layout.nb_channels > 0) av_channel_layout_copy(&in_layout, &actx_->ch_layout);
        else av_channel_layout_default(&in_layout, 2);
        int rc = swr_alloc_set_opts2(&swr_, &out_layout, AV_SAMPLE_FMT_S16, audio_rate_, &in_layout,
                                     actx_->sample_fmt, actx_->sample_rate, 0, nullptr);
        av_channel_layout_uninit(&out_layout);
        av_channel_layout_uninit(&in_layout);
        if (rc < 0 || !swr_) return false;
#else
        int64_t in_layout = actx_->channel_layout ? (int64_t)actx_->channel_layout
                                                   : av_get_default_channel_layout(actx_->channels);
        swr_ = swr_alloc_set_opts(nullptr, AV_CH_LAYOUT_STEREO, AV_SAMPLE_FMT_S16, audio_rate_,
                                  in_layout, actx_->sample_fmt, actx_->sample_rate, 0, nullptr);
        if (!swr_) return false;
#endif
        return swr_init(swr_) >= 0;
    }

    bool setup_output()
    {
        int vw = vctx_->width > 0 ? vctx_->width : fc_->streams[vidx_]->codecpar->width;
        int vh = vctx_->height > 0 ? vctx_->height : fc_->streams[vidx_]->codecpar->height;
        if (vw <= 0 || vh <= 0) return fail(VIDEO_REASON_VIDEO_RESOLUTION);
        video_fit_size(vw, vh, opts_.out_max_w, opts_.out_max_h, &out_w_, &out_h_);

        if (opts_.sink == VIDEO_SOFT_SINK_SURFACE) return fail(VIDEO_REASON_SURFACE);
        out_fmt_ = frame_pix_to_av(opts_.pix_fmt);
        if (!opts_.frame_cb || out_fmt_ == AV_PIX_FMT_NONE) return fail(VIDEO_REASON_SURFACE);
        int need = av_image_alloc(out_data_, out_linesize_, out_w_, out_h_, out_fmt_, 16);
        if (need < 0) return fail(VIDEO_REASON_DECODER_ERROR);
        out_mem_ = out_data_[0];
        return true;
    }

    void stop_threads()
    {
        if (!started_) return;
        abort_ = true;
        vq_.abort();
        aq_.abort();
        if (audio_) audio_->abort();
        demux_cv_.notify_all();
        ctl_cv_.notify_all();
        ev_cv_.notify_all();
        if (demux_.joinable()) demux_.join();
        if (vthread_.joinable()) vthread_.join();
        if (athread_.joinable()) athread_.join();
        if (audio_) {
            audio_->close();
            delete audio_;
            audio_ = nullptr;
        }
        started_ = false;
    }

    void shutdown()
    {
        stop_threads();
        if (sws_) {
            sws_freeContext(sws_);
            sws_ = nullptr;
        }
        if (swr_) swr_free(&swr_);
        if (out_mem_) {
            av_freep(&out_mem_);
            memset(out_data_, 0, sizeof(out_data_));
        }
        if (vctx_) avcodec_free_context(&vctx_);
        if (actx_) avcodec_free_context(&actx_);
        if (fc_) avformat_close_input(&fc_);
        vidx_ = aidx_ = -1;
        opened_ = false;
    }

    void demux_loop()
    {
        AVPacket *pkt = av_packet_alloc();
        int serial = 0;
        while (!abort_) {
            long long target = -1;
            {
                std::lock_guard<std::mutex> g(sm_);
                if (seek_pending_) {
                    target = seek_target_;
                    serial = serial_;
                    seek_pending_ = false;
                }
            }
            if (target >= 0) {
                int64_t ts = (target + start_ms_) * (AV_TIME_BASE / 1000);
                av_seek_frame(fc_, -1, ts, AVSEEK_FLAG_BACKWARD);
                vq_.flush();
                aq_.flush();
                Item f = {nullptr, true, false, target, 0, serial};
                vq_.push(f);
                if (aidx_ >= 0) aq_.push(f);
                eof_ = false;
                continue;
            }
            if (eof_) {
                std::unique_lock<std::mutex> lk(sm_);
                demux_cv_.wait_for(lk, std::chrono::milliseconds(20),
                                   [this] { return seek_pending_ || abort_.load(); });
                continue;
            }
            int rc = av_read_frame(fc_, pkt);
            if (rc < 0) {
                eof_ = true;
                Item e = {nullptr, false, true, 0, 0, serial};
                vq_.push(e);
                if (aidx_ >= 0) aq_.push(e);
                continue;
            }
            Item it = {nullptr, false, false, 0, (size_t)pkt->size, serial};
            if (pkt->stream_index == vidx_ || pkt->stream_index == aidx_) {
                it.pkt = av_packet_alloc();
                av_packet_move_ref(it.pkt, pkt);
                bool ok = (it.pkt->stream_index == vidx_) ? vq_.push(it) : aq_.push(it);
                if (!ok) break;
            } else {
                av_packet_unref(pkt);
            }
        }
        av_packet_free(&pkt);
    }

    bool wait_if_paused()
    {
        std::unique_lock<std::mutex> lk(ctl_m_);
        while (paused_ && !abort_) ctl_cv_.wait_for(lk, std::chrono::milliseconds(50));
        return !abort_;
    }

    long long clock_ms()
    {
        std::lock_guard<std::mutex> g(cm_);
        return pos_locked();
    }

    int current_serial()
    {
        std::lock_guard<std::mutex> g(sm_);
        return serial_;
    }

    void video_loop()
    {
        lower_this_thread(kVideoThreadNice);
        AVFrame *frame = av_frame_alloc();
        AVStream *st = fc_->streams[vidx_];
        int errors = 0;
        int rendered_serial = -1;
        if (opts_.startup_delay_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(opts_.startup_delay_ms));
        while (!abort_) {
            Item it;
            if (!vq_.pop(&it, 50)) continue;
            pkt_serial_ = it.serial;
            if (it.flush) {
                avcodec_flush_buffers(vctx_);
                drop_until_ = it.target_ms;
                level_ = base_level_;
                apply_level();
                rendered_serial = -1;
                continue;
            }
            if (it.eos) {
                avcodec_send_packet(vctx_, nullptr);
                drain_video(frame, st, &errors, &rendered_serial);
                break;
            }
            int rc = avcodec_send_packet(vctx_, it.pkt);
            av_packet_free(&it.pkt);
            if (rc < 0 && rc != AVERROR(EAGAIN)) {
                if (++errors > kMaxDecodeErrors && !first_frame_) raise_error(VIDEO_REASON_DECODER_ERROR);
                continue;
            }
            drain_video(frame, st, &errors, &rendered_serial);
        }
        av_frame_free(&frame);
        v_done_ = true;
        finish_if_done();
    }

    void drain_video(AVFrame *frame, AVStream *st, int *errors, int *rendered_serial)
    {
        while (!abort_) {
            int rc = avcodec_receive_frame(vctx_, frame);
            if (rc < 0) {
                if (rc != AVERROR(EAGAIN) && rc != AVERROR_EOF && ++(*errors) > kMaxDecodeErrors && !first_frame_)
                    raise_error(VIDEO_REASON_DECODER_ERROR);
                return;
            }
            *errors = 0;
            if (opts_.decode_delay_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(opts_.decode_delay_ms));
            int64_t ts = frame->best_effort_timestamp;
            long long pts_ms = ts == AV_NOPTS_VALUE ? 0
                : (long long)(ts * av_q2d(st->time_base) * 1000.0) - start_ms_;
            present(frame, pts_ms, rendered_serial);
            av_frame_unref(frame);
        }
    }

    void present(AVFrame *frame, long long pts_ms, int *rendered_serial)
    {
        int serial = pkt_serial_;
        if (serial != current_serial()) return;
        decoded_++;
        if (drop_until_ >= 0) {
            if (pts_ms < drop_until_) return;
            drop_until_ = -1;
        }
        bool first_after_seek = *rendered_serial != serial;
        if (!clock_started_) start_clock(pts_ms);
        for (;;) {
            if (abort_) return;
            if (current_serial() != serial) return;
            if (paused_ && first_after_seek) break;
            if (paused_) {
                std::unique_lock<std::mutex> lk(ctl_m_);
                ctl_cv_.wait_for(lk, std::chrono::milliseconds(20));
                continue;
            }
            long long ahead = pts_ms - clock_ms();
            if (ahead <= 2) break;
            std::unique_lock<std::mutex> lk(ctl_m_);
            ctl_cv_.wait_for(lk, std::chrono::milliseconds(ahead > 10 ? 10 : ahead));
        }
        long long late = clock_ms() - pts_ms;
        adapt(late);
        if (late > kLateDropMs && !first_after_seek && first_frame_ &&
            mono_ms() - last_render_ms_ < kMaxStallMs) {
            dropped_++;
            return;
        }
        if (!render(frame, pts_ms)) return;
        last_render_ms_ = mono_ms();
        {
            long long l = late < 0 ? 0 : late;
            late_sum_ += l;
            if (l > late_max_) late_max_ = (int)l;
            rendered_++;
        }
        *rendered_serial = serial;
        if (!first_frame_) {
            std::lock_guard<std::mutex> lk(ev_m_);
            first_frame_ = true;
            ev_cv_.notify_all();
        }
    }

    void start_clock(long long pts_ms)
    {
        {
            std::lock_guard<std::mutex> g(cm_);
            ref_pos_ = pts_ms;
            ref_time_ = mono_ms();
            running_ = true;
        }
        {
            std::lock_guard<std::mutex> lk(ev_m_);
            clock_started_ = true;
        }
        ev_cv_.notify_all();
    }

    bool wait_clock()
    {
        if (clock_started_) return !abort_;
        std::unique_lock<std::mutex> lk(ev_m_);
        ev_cv_.wait_for(lk, std::chrono::milliseconds(3000),
                        [this] { return clock_started_.load() || abort_.load() || error_.load(); });
        return !abort_;
    }

    void apply_level()
    {
        vctx_->skip_frame = level_ >= 2 ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
        vctx_->skip_loop_filter = level_ >= 1 ? AVDISCARD_ALL : AVDISCARD_DEFAULT;
        if (level_ >= 1) vctx_->flags2 |= AV_CODEC_FLAG2_FAST;
        else vctx_->flags2 &= ~AV_CODEC_FLAG2_FAST;
    }

    void adapt(long long late)
    {
        int want = late > 400 ? 2 : (late > 150 ? 1 : 0);
        if (want < base_level_) want = base_level_;
        int cur = level_;
        int next = cur;
        long long now = mono_ms();
        if (want > cur) {
            next = want;
            good_since_ = 0;
        } else if (want < cur) {
            if (late < 40) {
                if (!good_since_) good_since_ = now;
                else if (now - good_since_ > 1500) {
                    next = cur - 1;
                    good_since_ = 0;
                }
            } else {
                good_since_ = 0;
            }
        }
        if (next != cur) {
            level_ = next;
            apply_level();
        }
    }

    int stats(VideoStats *s) override
    {
        int r = rendered_;
        s->decoded = decoded_;
        s->rendered = r;
        s->dropped = dropped_;
        s->degrade_level = level_;
        s->late_avg_ms = r ? (int)(late_sum_ / r) : 0;
        s->late_max_ms = late_max_;
        s->sws_us_avg = r ? (int)(sws_us_ / r) : 0;
        s->cb_us_avg = r ? (int)(cb_us_ / r) : 0;
        return 0;
    }

    bool render(AVFrame *frame, long long pts_ms)
    {
        uint8_t *data[4];
        int linesize[4];
        memcpy(data, out_data_, sizeof(data));
        memcpy(linesize, out_linesize_, sizeof(linesize));
        long long t0 = mono_us();
        bool fast = (frame->format == AV_PIX_FMT_YUV420P || frame->format == AV_PIX_FMT_YUVJ420P) &&
                    (out_fmt_ == AV_PIX_FMT_RGB565LE || out_fmt_ == AV_PIX_FMT_BGRA);
        if (fast) {
            bool full = frame->format == AV_PIX_FMT_YUVJ420P || frame->color_range == AVCOL_RANGE_JPEG;
            bool bt709 = frame->colorspace == AVCOL_SPC_BT709 ||
                         (frame->colorspace == AVCOL_SPC_UNSPECIFIED && frame->height >= 720);
            if (!conv_.convert(frame->data[0], frame->linesize[0], frame->data[1], frame->linesize[1],
                               frame->data[2], frame->linesize[2], frame->width, frame->height, full, bt709,
                               data[0], linesize[0], out_w_, out_h_,
                               out_fmt_ == AV_PIX_FMT_RGB565LE ? VCONV_RGB565 : VCONV_BGRA))
                return false;
        } else {
            int sws_flags = (frame->width != out_w_ || frame->height != out_h_) ? SWS_POINT : SWS_FAST_BILINEAR;
            sws_ = sws_getCachedContext(sws_, frame->width, frame->height, (AVPixelFormat)frame->format,
                                        out_w_, out_h_, out_fmt_, sws_flags, nullptr, nullptr, nullptr);
            if (!sws_) return false;
            sws_scale(sws_, frame->data, frame->linesize, 0, frame->height, data, linesize);
        }
        long long t1 = mono_us();
        sws_us_ += t1 - t0;
        VideoFrame vf;
        vf.data = data[0];
        vf.width = out_w_;
        vf.height = out_h_;
        vf.stride = linesize[0];
        vf.pix_fmt = opts_.pix_fmt;
        vf.pts_ms = pts_ms;
        opts_.frame_cb(&vf, opts_.frame_user);
        cb_us_ += mono_us() - t1;
        return true;
    }

    void audio_loop()
    {
        AVFrame *frame = av_frame_alloc();
        AVStream *st = fc_->streams[aidx_];
        std::vector<int16_t> out;
        int drop_serial = -1;
        while (!abort_) {
            Item it;
            if (!aq_.pop(&it, 50)) continue;
            apkt_serial_ = it.serial;
            if (it.flush) {
                avcodec_flush_buffers(actx_);
                if (swr_) swr_init(swr_);
                if (audio_) audio_->flush();
                audio_drop_until_ = it.target_ms;
                drop_serial = -1;
                continue;
            }
            if (it.eos) {
                avcodec_send_packet(actx_, nullptr);
                drain_audio(frame, st, &out);
                break;
            }
            int rc = avcodec_send_packet(actx_, it.pkt);
            av_packet_free(&it.pkt);
            if (rc < 0 && rc != AVERROR(EAGAIN)) continue;
            drain_audio(frame, st, &out);
        }
        (void)drop_serial;
        av_frame_free(&frame);
        a_done_ = true;
        finish_if_done();
    }

    void drain_audio(AVFrame *frame, AVStream *st, std::vector<int16_t> *out)
    {
        while (!abort_) {
            if (avcodec_receive_frame(actx_, frame) < 0) return;
            if (apkt_serial_ != current_serial()) {
                av_frame_unref(frame);
                continue;
            }
            int64_t ts = frame->best_effort_timestamp;
            long long pts_ms = ts == AV_NOPTS_VALUE ? -1
                : (long long)(ts * av_q2d(st->time_base) * 1000.0) - start_ms_;
            if (audio_drop_until_ >= 0) {
                if (pts_ms >= 0 && pts_ms < audio_drop_until_) {
                    av_frame_unref(frame);
                    continue;
                }
                audio_drop_until_ = -1;
            }
            if (!wait_clock()) return;
            if (!wait_if_paused()) return;
            if (apkt_serial_ != current_serial()) {
                av_frame_unref(frame);
                continue;
            }
            int cap = (int)av_rescale_rnd(swr_get_delay(swr_, actx_->sample_rate) + frame->nb_samples,
                                          audio_rate_, actx_->sample_rate, AV_ROUND_UP) + 32;
            out->resize((size_t)cap * 2);
            uint8_t *dst[1] = {(uint8_t *)out->data()};
            int n = swr_convert(swr_, dst, cap, (const uint8_t **)frame->extended_data, frame->nb_samples);
            if (n > 0) write_audio(out->data(), n, pts_ms);
            av_frame_unref(frame);
        }
    }

    void write_audio(const int16_t *samples, int frames, long long pts_ms)
    {
        if (audio_ok_ && audio_) {
            if (audio_->write(samples, frames) < 0) audio_ok_ = false;
            if (pts_ms >= 0 && !paused_) {
                long long end = pts_ms + (long long)frames * 1000 / audio_rate_ - audio_->delay_ms();
                std::lock_guard<std::mutex> g(cm_);
                if (running_) {
                    ref_pos_ = end;
                    ref_time_ = mono_ms();
                }
            }
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds((long long)frames * 1000 / audio_rate_));
        }
    }

    void raise_error(VideoReason r)
    {
        bool expected = false;
        if (!error_.compare_exchange_strong(expected, true)) return;
        sink_.on_reason(sink_.user, r, 0);
        {
            std::lock_guard<std::mutex> lk(ev_m_);
        }
        ev_cv_.notify_all();
        sink_.on_state(sink_.user, VIDEO_STATE_ERROR);
    }

    void finish_if_done()
    {
        if (!v_done_ || !a_done_ || abort_) return;
        bool expected = false;
        {
            std::lock_guard<std::mutex> g(cm_);
            if (finished_) return;
            finished_ = true;
            ref_pos_ = dur_ms_ > 0 ? dur_ms_ : pos_locked();
            running_ = false;
        }
        (void)expected;
        if (!error_) sink_.on_state(sink_.user, VIDEO_STATE_ENDED);
    }

    BackendSink sink_;
    SoftOptions opts_;
    AVFormatContext *fc_;
    AVCodecContext *vctx_;
    AVCodecContext *actx_;
    int vidx_;
    int aidx_;
    PacketQueue vq_;
    PacketQueue aq_;
    IAtcSurface *surface_;
    AudioSink *audio_;
    SwsContext *sws_;
    YuvConverter conv_;
    SwrContext *swr_;
    int out_w_;
    int out_h_;
    AVPixelFormat out_fmt_;
    uint8_t *out_data_[4];
    int out_linesize_[4];
    uint8_t *out_mem_;
    long long dur_ms_;
    long long start_ms_;
    bool opened_;
    bool started_;
    std::atomic<bool> abort_;
    std::atomic<bool> paused_;
    std::atomic<bool> eof_;
    std::atomic<bool> v_done_;
    std::atomic<bool> a_done_;
    std::atomic<bool> first_frame_;
    std::atomic<bool> error_;
    bool seek_pending_;
    long long seek_target_;
    int serial_;
    long long drop_until_;
    long long last_render_ms_ = 0;
    std::atomic<bool> clock_started_{false};
    std::atomic<int> level_{0};
    int base_level_ = 0;
    long long good_since_ = 0;
    std::atomic<int> decoded_{0};
    std::atomic<int> rendered_{0};
    std::atomic<long long> late_sum_{0};
    std::atomic<int> late_max_{0};
    std::atomic<long long> sws_us_{0};
    std::atomic<long long> cb_us_{0};
    int pkt_serial_ = 0;
    int apkt_serial_ = 0;
    long long audio_drop_until_ = -1;
    int start_pos_ = 0;
    long long ref_pos_;
    long long ref_time_;
    bool running_;
    std::atomic<int> dropped_;
    int audio_rate_;
    bool audio_ok_;
    bool finished_;
    std::mutex cm_;
    std::mutex sm_;
    std::mutex ctl_m_;
    std::mutex ev_m_;
    std::condition_variable ctl_cv_;
    std::condition_variable ev_cv_;
    std::condition_variable demux_cv_;
    std::thread demux_;
    std::thread vthread_;
    std::thread athread_;
};

}

PlayBackend *video_soft_create(const BackendSink &sink, const SoftOptions &opts)
{
    return new (std::nothrow) SoftBackend(sink, opts);
}

int video_soft_available(void) { return 1; }

#endif
