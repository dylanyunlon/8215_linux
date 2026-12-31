#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "video_audio.h"
#include "video_backend.h"
#include "video_player.h"

namespace {

const int kDefaultWidth = 1024;
const int kDefaultHeight = 600;
const int kDefaultZOrder = 3;
const int kFallbackDelayMs = 1000;
const int kResumeMinMs = 1000;

long long mono_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

}

struct SinkCtx {
    VideoPlayer *player;
    VideoBackend kind;
};

struct VideoPlayer {
    VideoPlayerConfig cfg;
    std::string hw_codecs;
    std::string soft_codecs;
    std::string soft_audio;
    std::string audio_device;
    std::mutex api_mtx;
    std::mutex st_mtx;
    VideoState state;
    VideoReason reason;
    int reason_detail;
    VideoBackend active_kind;
    VideoMediaInfo info;
    bool info_valid;
    std::string path;
    std::unique_ptr<PlayBackend> hw;
    std::unique_ptr<PlayBackend> soft;
    SinkCtx hw_sink;
    SinkCtx soft_sink_ctx;
    VideoFrameCb frame_cb;
    void *frame_user;
    int frame_fmt;
    int frame_max_w;
    int frame_max_h;
    AudioSinkFactory audio_factory;
    int test_decode_delay_ms;
    int test_startup_delay_ms;
    bool defer;
    bool deferred_set;
    VideoReason deferred_reason;
    int deferred_detail;
    PlayBackend *active;
    IAtcSurface *surface;
    int surface_fmt;
    int surface_w;
    int surface_h;
    int win_x, win_y, win_w, win_h;
    int zorder;
    bool visible;
    VideoStateCb state_cb;
    void *state_user;
    VideoReasonCb reason_cb;
    void *reason_user;
    std::thread fb_thread;
    std::condition_variable fb_cv;
    bool fb_quit;
    bool fb_allowed;
    bool fb_pending;
    bool fb_holding;
    long long fb_due;
    int fb_delay_ms;
    int fb_gen;
    int gen;
    VideoReason fb_reason;
    int fb_detail;
    int hold_pos_ms;
    int hold_dur_ms;
};

namespace {

void set_state(VideoPlayer *p, VideoState s)
{
    VideoStateCb cb;
    void *user;
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        if (p->state == s) return;
        p->state = s;
        cb = p->state_cb;
        user = p->state_user;
    }
    if (cb) cb(s, user);
}

void set_reason(VideoPlayer *p, VideoReason r, int detail)
{
    VideoReasonCb cb;
    void *user;
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        if (p->reason == VIDEO_REASON_NONE || r != VIDEO_REASON_SEEK_UNSUPPORTED) {
            p->reason = r;
            p->reason_detail = detail;
        }
        cb = p->reason_cb;
        user = p->reason_user;
    }
    if (cb) cb(r, detail, user);
}

bool from_active(const SinkCtx *c)
{
    std::lock_guard<std::mutex> g(c->player->st_mtx);
    return c->player->active_kind == c->kind;
}

bool hw_failure_reason(VideoReason r)
{
    return (r >= VIDEO_REASON_VIDEO_RESOLUTION && r <= VIDEO_REASON_VIDEO_PARSER) ||
           r == VIDEO_REASON_VIDEO_DATA || r == VIDEO_REASON_DECODER_ERROR ||
           r == VIDEO_REASON_SERVER_DIED;
}

bool schedule_fallback(VideoPlayer *p, VideoReason r, int detail)
{
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        if (!p->fb_allowed || p->active_kind != VIDEO_BACKEND_HW) return false;
        if (p->state != VIDEO_STATE_PLAYING && p->state != VIDEO_STATE_PAUSED) return false;
        if (r != VIDEO_REASON_NONE && p->fb_reason == VIDEO_REASON_NONE) {
            p->fb_reason = r;
            p->fb_detail = detail;
        }
        if (!p->fb_pending) {
            p->fb_pending = true;
            p->fb_gen = p->gen;
            p->fb_due = mono_ms() + p->fb_delay_ms;
        }
    }
    p->fb_cv.notify_all();
    return true;
}

void cancel_fallback_locked(VideoPlayer *p)
{
    p->gen++;
    p->fb_allowed = false;
    p->fb_pending = false;
    p->fb_holding = false;
    p->fb_reason = VIDEO_REASON_NONE;
    p->fb_detail = 0;
}

void sink_state(void *u, VideoState s)
{
    SinkCtx *c = static_cast<SinkCtx *>(u);
    if (!from_active(c)) return;
    {
        std::lock_guard<std::mutex> g(c->player->st_mtx);
        if (c->player->defer &&
            (s == VIDEO_STATE_ERROR || s == VIDEO_STATE_STOPPED || s == VIDEO_STATE_ENDED))
            return;
    }
    if (c->kind == VIDEO_BACKEND_HW && s == VIDEO_STATE_ERROR &&
        schedule_fallback(c->player, VIDEO_REASON_NONE, 0))
        return;
    set_state(c->player, s);
}

void sink_reason(void *u, VideoReason r, int detail)
{
    SinkCtx *c = static_cast<SinkCtx *>(u);
    if (!from_active(c)) return;
    {
        std::lock_guard<std::mutex> g(c->player->st_mtx);
        if (c->player->defer) {
            c->player->deferred_set = true;
            c->player->deferred_reason = r;
            c->player->deferred_detail = detail;
            return;
        }
    }
    if (c->kind == VIDEO_BACKEND_HW && hw_failure_reason(r) && schedule_fallback(c->player, r, detail))
        return;
    set_reason(c->player, r, detail);
}

void fitted_rect(VideoPlayer *p, int *x, int *y, int *w, int *h)
{
    int iw = 0;
    int ih = 0;
    *x = p->win_x;
    *y = p->win_y;
    *w = p->win_w;
    *h = p->win_h;
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        if (p->info_valid) {
            iw = p->info.width;
            ih = p->info.height;
        }
    }
    if (!p->cfg.window_fit || iw <= 0 || ih <= 0) return;
    if ((long long)p->win_w * ih <= (long long)p->win_h * iw) {
        *w = p->win_w;
        *h = (int)((long long)p->win_w * ih / iw) & ~1;
    } else {
        *h = p->win_h;
        *w = (int)((long long)p->win_h * iw / ih) & ~1;
    }
    if (*w < 2) *w = 2;
    if (*h < 2) *h = 2;
    *x = p->win_x + (p->win_w - *w) / 2;
    *y = p->win_y + (p->win_h - *h) / 2;
}

void apply_surface_props(VideoPlayer *p)
{
    int x, y, w, h;
    if (!p->surface) return;
    fitted_rect(p, &x, &y, &w, &h);
    IAtcSurface_setLayerZOrder(p->surface, (u_int32_t)p->zorder);
    IAtcSurface_setWindow(p->surface, x, y, w, h);
    if (p->visible) IAtcSurface_show(p->surface);
    else IAtcSurface_hide(p->surface);
}

void drop_surface(VideoPlayer *p)
{
    if (p->surface) IAtcSurface_release(p->surface);
    p->surface = nullptr;
    p->surface_w = 0;
    p->surface_h = 0;
    p->surface_fmt = 0;
}

bool ensure_surface(VideoPlayer *p, int fmt, int w, int h)
{
    if (p->surface && p->surface_fmt == fmt && p->surface_w == w && p->surface_h == h) return true;
    drop_surface(p);
    p->surface = atc_createsurface(ATCSURF_TYPE_DEFAULT, w, h, fmt);
    if (!p->surface) return false;
    p->surface_fmt = fmt;
    p->surface_w = w;
    p->surface_h = h;
    apply_surface_props(p);
    return true;
}

void sink_init(VideoPlayer *p, SinkCtx *c, VideoBackend kind, BackendSink *s)
{
    c->player = p;
    c->kind = kind;
    s->on_state = sink_state;
    s->on_reason = sink_reason;
    s->user = c;
}

int fail(VideoPlayer *p, VideoReason r, int detail)
{
    set_reason(p, r, detail);
    set_state(p, VIDEO_STATE_ERROR);
    return -1;
}

int choose_backend(const VideoPlayerConfig *cfg, const VideoMediaInfo *info, int hw_avail,
                   int soft_avail, VideoBackend *kind, VideoReason *why, int *detail)
{
    int hw_detail = 0;
    int soft_detail = 0;
    VideoReason hw_r = hw_avail ? video_caps_check(info, cfg->hw_video_codecs, nullptr,
                                                   &cfg->hw_limits, &hw_detail)
                                : VIDEO_REASON_BACKEND_UNAVAILABLE;
    VideoReason soft_r = soft_avail ? video_caps_check(info, cfg->soft_video_codecs,
                                                       cfg->soft_audio_codecs,
                                                       &cfg->soft_limits, &soft_detail)
                                    : VIDEO_REASON_BACKEND_UNAVAILABLE;
    if (info->probe_incomplete) {
        if (hw_avail) hw_r = VIDEO_REASON_NONE;
        if (soft_avail) soft_r = VIDEO_REASON_VIDEO_CODEC;
    }
    *kind = VIDEO_BACKEND_NONE;
    *why = VIDEO_REASON_NONE;
    *detail = 0;
    if (cfg->prefer != VIDEO_PREFER_SOFT && hw_r == VIDEO_REASON_NONE) {
        *kind = VIDEO_BACKEND_HW;
        return 0;
    }
    if (cfg->prefer != VIDEO_PREFER_HW && soft_r == VIDEO_REASON_NONE) {
        *kind = VIDEO_BACKEND_SOFT;
        return 0;
    }
    if (cfg->prefer == VIDEO_PREFER_SOFT || hw_r == VIDEO_REASON_BACKEND_UNAVAILABLE) {
        *why = soft_r;
        *detail = soft_detail;
    } else {
        *why = hw_r;
        *detail = hw_detail;
    }
    return -1;
}

bool soft_possible(VideoPlayer *p)
{
    if (p->cfg.prefer != VIDEO_PREFER_AUTO || !video_soft_available() || !p->info_valid) return false;
    if (p->cfg.soft_sink == VIDEO_SOFT_SINK_FRAME && !p->frame_cb) return false;
    int d = 0;
    return video_caps_check(&p->info, p->cfg.soft_video_codecs, p->cfg.soft_audio_codecs,
                            &p->cfg.soft_limits, &d) == VIDEO_REASON_NONE;
}

void set_defer(VideoPlayer *p, bool on)
{
    std::lock_guard<std::mutex> g(p->st_mtx);
    p->defer = on;
    p->deferred_set = false;
    p->deferred_reason = VIDEO_REASON_NONE;
    p->deferred_detail = 0;
}

void release_deferred(VideoPlayer *p)
{
    bool had;
    VideoReason r;
    int d;
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        had = p->deferred_set;
        r = p->deferred_reason;
        d = p->deferred_detail;
        p->defer = false;
        p->deferred_set = false;
    }
    if (had) set_reason(p, r, d);
}

int open_soft(VideoPlayer *p, const char *path, const VideoMediaInfo *mi, bool probed)
{
    SoftOptions o;
    o.sink = p->cfg.soft_sink;
    o.frame_cb = p->frame_cb;
    o.frame_user = p->frame_user;
    o.audio_factory = p->audio_factory;
    o.audio_device = p->audio_device;
    o.start_timeout_ms = p->cfg.soft_start_timeout_ms;
    o.fast_pixels = p->cfg.soft_fast_pixels;
    o.decode_delay_ms = p->test_decode_delay_ms;
    o.startup_delay_ms = p->test_startup_delay_ms;
    if (o.sink == VIDEO_SOFT_SINK_SURFACE) {
        o.pix_fmt = p->cfg.soft_pix_fmt;
        o.out_max_w = p->cfg.soft_limits.max_width;
        o.out_max_h = p->cfg.soft_limits.max_height;
        int ow = 0;
        int oh = 0;
        int vw = probed && mi->width > 0 ? mi->width : o.out_max_w;
        int vh = probed && mi->height > 0 ? mi->height : o.out_max_h;
        video_fit_size(vw, vh, o.out_max_w, o.out_max_h, &ow, &oh);
        if (!ensure_surface(p, o.pix_fmt, ow, oh)) return fail(p, VIDEO_REASON_SURFACE, 0);
    } else {
        if (!p->frame_cb) return fail(p, VIDEO_REASON_SURFACE, 0);
        o.pix_fmt = p->frame_fmt;
        o.out_max_w = p->frame_max_w;
        o.out_max_h = p->frame_max_h;
        drop_surface(p);
    }
    BackendSink sink;
    sink_init(p, &p->soft_sink_ctx, VIDEO_BACKEND_SOFT, &sink);
    p->soft.reset(video_soft_create(sink, o));
    if (!p->soft) return fail(p, VIDEO_REASON_BACKEND_UNAVAILABLE, 0);
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        p->active = p->soft.get();
        p->active_kind = VIDEO_BACKEND_SOFT;
    }
    if (!p->soft->open(path, p->surface)) {
        {
            std::lock_guard<std::mutex> g(p->st_mtx);
            p->active = nullptr;
            p->active_kind = VIDEO_BACKEND_NONE;
        }
        set_state(p, VIDEO_STATE_ERROR);
        return -1;
    }
    set_state(p, VIDEO_STATE_READY);
    return 0;
}

void fallback_failed(VideoPlayer *p, VideoReason held, int detail)
{
    if (p->active) p->active->stop();
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        p->fb_holding = false;
    }
    if (video_player_get_reason(p) == VIDEO_REASON_NONE)
        set_reason(p, held != VIDEO_REASON_NONE ? held : VIDEO_REASON_DECODER_ERROR, detail);
    set_state(p, VIDEO_STATE_ERROR);
}

void run_fallback(VideoPlayer *p, int gen)
{
    std::lock_guard<std::mutex> api(p->api_mtx);
    VideoReason held;
    int held_detail;
    bool was_paused;
    PlayBackend *hw;
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        if (p->fb_quit || !p->fb_pending || p->fb_gen != gen || p->gen != gen ||
            p->active_kind != VIDEO_BACKEND_HW || !p->active) {
            if (p->fb_gen == gen) p->fb_pending = false;
            return;
        }
        p->fb_pending = false;
        p->fb_allowed = false;
        held = p->fb_reason;
        held_detail = p->fb_detail;
        p->fb_reason = VIDEO_REASON_NONE;
        p->fb_detail = 0;
        was_paused = p->state == VIDEO_STATE_PAUSED;
        hw = p->active;
    }
    int pos = hw->last_position_ms();
    int dur = hw->duration_ms();
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        p->hold_pos_ms = pos;
        p->hold_dur_ms = dur;
        p->fb_holding = true;
        p->active = nullptr;
        p->active_kind = VIDEO_BACKEND_NONE;
    }
    hw->stop();
    if (access(p->path.c_str(), R_OK) != 0) {
        fallback_failed(p, held != VIDEO_REASON_NONE ? held : VIDEO_REASON_OPEN_FAILED, held_detail);
        return;
    }
    VideoMediaInfo mi = p->info;
    if (open_soft(p, p->path.c_str(), &mi, true) != 0) {
        fallback_failed(p, held, held_detail);
        return;
    }
    if (pos > kResumeMinMs && (dur <= 0 || pos < dur - kResumeMinMs)) p->active->seek(pos);
    if (!p->active->play()) {
        fallback_failed(p, held, held_detail);
        return;
    }
    if (was_paused) p->active->pause();
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        p->fb_holding = false;
    }
    set_state(p, was_paused ? VIDEO_STATE_PAUSED : VIDEO_STATE_PLAYING);
}

void fallback_main(VideoPlayer *p)
{
    std::unique_lock<std::mutex> lk(p->st_mtx);
    while (!p->fb_quit) {
        if (!p->fb_pending) {
            p->fb_cv.wait(lk);
            continue;
        }
        long long now = mono_ms();
        if (now < p->fb_due) {
            p->fb_cv.wait_for(lk, std::chrono::milliseconds(p->fb_due - now));
            continue;
        }
        int gen = p->fb_gen;
        lk.unlock();
        run_fallback(p, gen);
        lk.lock();
    }
}

int open_locked(VideoPlayer *p, const char *path)
{
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        cancel_fallback_locked(p);
    }
    if (p->active) p->active->stop();
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        p->active = nullptr;
        p->active_kind = VIDEO_BACKEND_NONE;
        p->reason = VIDEO_REASON_NONE;
        p->reason_detail = 0;
    }
    set_state(p, VIDEO_STATE_OPENING);
    p->path = path;

    VideoMediaInfo mi;
    bool probed = video_player_probe(path, &mi) == 0;
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        p->info = mi;
        p->info_valid = probed;
    }

    VideoBackend kind = VIDEO_BACKEND_HW;
    if (probed) {
        VideoReason why = VIDEO_REASON_NONE;
        int detail = 0;
        if (choose_backend(&p->cfg, &mi, 1, video_soft_available(), &kind, &why, &detail) != 0)
            return fail(p, why, detail);
    } else if (p->cfg.prefer == VIDEO_PREFER_SOFT) {
        return fail(p, VIDEO_REASON_OPEN_FAILED, 0);
    }
    if (kind == VIDEO_BACKEND_SOFT) return open_soft(p, path, &mi, probed);

    int sw = probed && mi.width > 0 ? mi.width : p->cfg.surface_width;
    int sh = probed && mi.height > 0 ? mi.height : p->cfg.surface_height;
    if (!ensure_surface(p, ATC_PIX_FMT_NV12M_PRIVATE1, sw, sh))
        return fail(p, VIDEO_REASON_SURFACE, 0);
    apply_surface_props(p);

    if (!p->hw) {
        BackendSink sink;
        sink_init(p, &p->hw_sink, VIDEO_BACKEND_HW, &sink);
        p->hw.reset(video_hw_create(sink, p->cfg.hw_start_timeout_ms, p->cfg.hw_settle_ms));
    }
    if (!p->hw) {
        if (soft_possible(p)) return open_soft(p, path, &mi, probed);
        return fail(p, VIDEO_REASON_BACKEND_UNAVAILABLE, 0);
    }

    bool can_fall_back = soft_possible(p);
    set_defer(p, can_fall_back);
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        p->active = p->hw.get();
        p->active_kind = VIDEO_BACKEND_HW;
    }
    if (!p->hw->open(path, p->surface)) {
        {
            std::lock_guard<std::mutex> g(p->st_mtx);
            p->active = nullptr;
            p->active_kind = VIDEO_BACKEND_NONE;
        }
        if (can_fall_back) {
            set_defer(p, false);
            return open_soft(p, path, &mi, probed);
        }
        set_state(p, VIDEO_STATE_ERROR);
        return -1;
    }
    set_defer(p, false);
    if (probed && mi.duration_ms > 0) p->hw->set_duration_hint((int)mi.duration_ms);
    set_state(p, VIDEO_STATE_READY);
    return 0;
}

}

void video_player_config_default(VideoPlayerConfig *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->prefer = VIDEO_PREFER_AUTO;
    cfg->surface_width = kDefaultWidth;
    cfg->surface_height = kDefaultHeight;
    cfg->window_x = 0;
    cfg->window_y = 0;
    cfg->window_w = kDefaultWidth;
    cfg->window_h = kDefaultHeight;
    cfg->zorder = kDefaultZOrder;
    cfg->window_fit = 1;
    cfg->soft_pix_fmt = ATC_PIX_FMT_NV12;
    cfg->hw_start_timeout_ms = 3000;
    cfg->hw_settle_ms = 500;
    cfg->soft_start_timeout_ms = 4000;
    cfg->soft_fast_pixels = 500000;
    cfg->soft_sink = VIDEO_SOFT_SINK_FRAME;
    cfg->hw_limits.max_width = 1920;
    cfg->hw_limits.max_height = 1088;
    cfg->hw_limits.max_fps = 60;
    cfg->hw_limits.max_bitrate_kbps = 0;
    cfg->soft_limits.max_width = 1280;
    cfg->soft_limits.max_height = 720;
    cfg->soft_limits.max_fps = 30;
    cfg->soft_limits.max_bitrate_kbps = 6000;
    cfg->hw_video_codecs = "h264,mpeg1video,mpeg2video,mpeg4,msmpeg4v3,h263,mjpeg,vc1,wmv3,wmv1,wmv2,vp6,vp6f,vp8,rv30,rv40";
    cfg->soft_video_codecs = "h264,mpeg4,msmpeg4v3,mpeg1video,mpeg2video,h263,mjpeg,vp8,wmv1,wmv2";
    cfg->soft_audio_codecs = "mp3,mp2,aac,ac3,flac,vorbis,wmav1,wmav2,alac,pcm_s16le,pcm_s24le,pcm_s32le,pcm_f32le";
    cfg->audio_device = "plughw:0,0";
}

VideoPlayer *video_player_create(const VideoPlayerConfig *cfg)
{
    VideoPlayer *p = new (std::nothrow) VideoPlayer();
    if (!p) return nullptr;
    if (cfg) p->cfg = *cfg;
    else video_player_config_default(&p->cfg);
    p->hw_codecs = p->cfg.hw_video_codecs ? p->cfg.hw_video_codecs : "";
    p->soft_codecs = p->cfg.soft_video_codecs ? p->cfg.soft_video_codecs : "";
    p->soft_audio = p->cfg.soft_audio_codecs ? p->cfg.soft_audio_codecs : "";
    p->audio_device = p->cfg.audio_device ? p->cfg.audio_device : "";
    p->cfg.hw_video_codecs = p->hw_codecs.c_str();
    p->cfg.soft_video_codecs = p->soft_codecs.c_str();
    p->cfg.soft_audio_codecs = p->soft_audio.c_str();
    p->cfg.audio_device = p->audio_device.c_str();
    p->state = VIDEO_STATE_IDLE;
    p->reason = VIDEO_REASON_NONE;
    p->reason_detail = 0;
    p->active_kind = VIDEO_BACKEND_NONE;
    memset(&p->info, 0, sizeof(p->info));
    p->info_valid = false;
    p->active = nullptr;
    p->surface = nullptr;
    p->surface_fmt = 0;
    p->surface_w = 0;
    p->surface_h = 0;
    p->win_x = p->cfg.window_x;
    p->win_y = p->cfg.window_y;
    p->win_w = p->cfg.window_w;
    p->win_h = p->cfg.window_h;
    p->zorder = p->cfg.zorder;
    p->visible = false;
    p->state_cb = nullptr;
    p->state_user = nullptr;
    p->reason_cb = nullptr;
    p->reason_user = nullptr;
    p->frame_cb = nullptr;
    p->frame_user = nullptr;
    p->frame_fmt = VIDEO_PIX_RGB565;
    p->frame_max_w = p->cfg.soft_limits.max_width;
    p->frame_max_h = p->cfg.soft_limits.max_height;
    p->audio_factory = video_alsa_create;
    p->test_decode_delay_ms = 0;
    p->test_startup_delay_ms = 0;
    p->defer = false;
    p->deferred_set = false;
    p->deferred_reason = VIDEO_REASON_NONE;
    p->deferred_detail = 0;
    p->fb_quit = false;
    p->fb_allowed = false;
    p->fb_pending = false;
    p->fb_holding = false;
    p->fb_due = 0;
    const char *delay = getenv("HCN_VIDEO_FALLBACK_MS");
    p->fb_delay_ms = delay && *delay ? atoi(delay) : kFallbackDelayMs;
    if (p->fb_delay_ms < 0) p->fb_delay_ms = 0;
    p->fb_gen = 0;
    p->gen = 0;
    p->fb_reason = VIDEO_REASON_NONE;
    p->fb_detail = 0;
    p->hold_pos_ms = 0;
    p->hold_dur_ms = 0;
    p->fb_thread = std::thread(fallback_main, p);
    return p;
}

void video_player_destroy(VideoPlayer *p)
{
    if (!p) return;
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        p->fb_quit = true;
        cancel_fallback_locked(p);
    }
    p->fb_cv.notify_all();
    if (p->fb_thread.joinable()) p->fb_thread.join();
    {
        std::lock_guard<std::mutex> g(p->api_mtx);
        {
            std::lock_guard<std::mutex> s(p->st_mtx);
            p->state_cb = nullptr;
            p->reason_cb = nullptr;
            p->active = nullptr;
            p->active_kind = VIDEO_BACKEND_NONE;
        }
        p->hw.reset();
        p->soft.reset();
        drop_surface(p);
    }
    delete p;
}

void video_player_set_state_callback(VideoPlayer *p, VideoStateCb cb, void *user)
{
    if (!p) return;
    std::lock_guard<std::mutex> g(p->st_mtx);
    p->state_cb = cb;
    p->state_user = user;
}

void video_player_set_reason_callback(VideoPlayer *p, VideoReasonCb cb, void *user)
{
    if (!p) return;
    std::lock_guard<std::mutex> g(p->st_mtx);
    p->reason_cb = cb;
    p->reason_user = user;
}

int video_player_set_frame_callback(VideoPlayer *p, VideoFrameCb cb, void *user, int pix_fmt,
                                    int max_width, int max_height)
{
    if (!p) return -1;
    if (cb && pix_fmt != VIDEO_PIX_RGB565 && pix_fmt != VIDEO_PIX_BGRA) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    p->frame_cb = cb;
    p->frame_user = user;
    if (cb) p->frame_fmt = pix_fmt;
    p->frame_max_w = max_width > 0 ? max_width : p->cfg.soft_limits.max_width;
    p->frame_max_h = max_height > 0 ? max_height : p->cfg.soft_limits.max_height;
    return 0;
}

void video_player_test_set_audio_factory(VideoPlayer *p, AudioSinkFactory factory)
{
    if (!p) return;
    std::lock_guard<std::mutex> g(p->api_mtx);
    p->audio_factory = factory;
}

void video_player_test_set_startup_delay(VideoPlayer *p, int delay_ms)
{
    if (!p) return;
    std::lock_guard<std::mutex> g(p->api_mtx);
    p->test_startup_delay_ms = delay_ms;
}

void video_player_test_set_decode_delay(VideoPlayer *p, int delay_ms)
{
    if (!p) return;
    std::lock_guard<std::mutex> g(p->api_mtx);
    p->test_decode_delay_ms = delay_ms;
}

int video_player_set_window(VideoPlayer *p, int x, int y, int w, int h)
{
    if (!p || w <= 0 || h <= 0) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    p->win_x = x;
    p->win_y = y;
    p->win_w = w;
    p->win_h = h;
    if (p->surface) {
        int fx, fy, fw, fh;
        fitted_rect(p, &fx, &fy, &fw, &fh);
        IAtcSurface_setWindow(p->surface, fx, fy, fw, fh);
    }
    return 0;
}

int video_player_set_zorder(VideoPlayer *p, int zorder)
{
    if (!p || zorder < 0) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    p->zorder = zorder;
    if (p->surface) IAtcSurface_setLayerZOrder(p->surface, (u_int32_t)zorder);
    return 0;
}

int video_player_show(VideoPlayer *p)
{
    if (!p) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    p->visible = true;
    if (p->surface) IAtcSurface_show(p->surface);
    return 0;
}

int video_player_hide(VideoPlayer *p)
{
    if (!p) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    p->visible = false;
    if (p->surface) IAtcSurface_hide(p->surface);
    return 0;
}

int video_player_set_audio_device(VideoPlayer *p, const char *device)
{
    if (!p) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    p->audio_device = device ? device : "";
    p->cfg.audio_device = p->audio_device.c_str();
    return 0;
}

int video_player_open(VideoPlayer *p, const char *path)
{
    if (!p || !path || !*path) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    return open_locked(p, path);
}

int video_player_play(VideoPlayer *p)
{
    if (!p) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    VideoState s = video_player_get_state(p);
    if (s == VIDEO_STATE_STOPPED || s == VIDEO_STATE_ENDED) {
        if (open_locked(p, p->path.c_str()) != 0) return -1;
    } else if (s == VIDEO_STATE_PAUSED) {
        return p->active && p->active->resume() ? 0 : -1;
    } else if (s != VIDEO_STATE_READY) {
        return s == VIDEO_STATE_PLAYING ? 0 : -1;
    }
    if (!p->active) return -1;
    bool hw_active = video_player_get_backend(p) == VIDEO_BACKEND_HW;
    bool can_fall_back = hw_active && soft_possible(p);
    set_defer(p, can_fall_back);
    bool ok = p->active->play();
    if (!ok && can_fall_back) {
        p->active->stop();
        {
            std::lock_guard<std::mutex> g(p->st_mtx);
            p->active = nullptr;
            p->active_kind = VIDEO_BACKEND_NONE;
        }
        set_defer(p, false);
        VideoMediaInfo mi = p->info;
        if (open_soft(p, p->path.c_str(), &mi, true) != 0) return -1;
        ok = p->active->play();
    } else {
        release_deferred(p);
    }
    if (!ok) {
        if (p->active) p->active->stop();
        VideoReason r = video_player_get_reason(p);
        if (r == VIDEO_REASON_NONE) set_reason(p, VIDEO_REASON_DECODER_ERROR, 0);
        set_state(p, VIDEO_STATE_ERROR);
        return -1;
    }
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        p->fb_allowed = can_fall_back && p->active_kind == VIDEO_BACKEND_HW;
    }
    set_state(p, VIDEO_STATE_PLAYING);
    return 0;
}

int video_player_pause(VideoPlayer *p)
{
    if (!p) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    if (!p->active || video_player_get_state(p) != VIDEO_STATE_PLAYING) return 0;
    return p->active->pause() ? 0 : -1;
}

int video_player_resume(VideoPlayer *p)
{
    if (!p) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    if (!p->active || video_player_get_state(p) != VIDEO_STATE_PAUSED) return 0;
    return p->active->resume() ? 0 : -1;
}

int video_player_stop(VideoPlayer *p)
{
    if (!p) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        cancel_fallback_locked(p);
    }
    VideoState s = video_player_get_state(p);
    if (!p->active || s == VIDEO_STATE_IDLE || s == VIDEO_STATE_STOPPED) return 0;
    p->active->stop();
    set_state(p, VIDEO_STATE_STOPPED);
    return 0;
}

int video_player_seek(VideoPlayer *p, int position_ms)
{
    if (!p || position_ms < 0) return -1;
    std::lock_guard<std::mutex> g(p->api_mtx);
    VideoState s = video_player_get_state(p);
    if (!p->active || (s != VIDEO_STATE_PLAYING && s != VIDEO_STATE_PAUSED)) return -1;
    int r = p->active->seek(position_ms);
    if (r != 0) set_reason(p, VIDEO_REASON_SEEK_UNSUPPORTED, 0);
    return r;
}

int video_player_get_position_ms(VideoPlayer *p)
{
    if (!p) return 0;
    PlayBackend *b;
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        if (p->fb_holding) return p->hold_pos_ms;
        b = p->active;
    }
    return b ? b->position_ms() : 0;
}

int video_player_get_duration_ms(VideoPlayer *p)
{
    if (!p) return 0;
    PlayBackend *b;
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        if (p->fb_holding && p->hold_dur_ms > 0) return p->hold_dur_ms;
        b = p->active;
    }
    return b ? b->duration_ms() : 0;
}

VideoState video_player_get_state(VideoPlayer *p)
{
    if (!p) return VIDEO_STATE_IDLE;
    std::lock_guard<std::mutex> g(p->st_mtx);
    return p->state;
}

VideoBackend video_player_get_backend(VideoPlayer *p)
{
    if (!p) return VIDEO_BACKEND_NONE;
    std::lock_guard<std::mutex> g(p->st_mtx);
    return p->active_kind;
}

VideoReason video_player_get_reason(VideoPlayer *p)
{
    if (!p) return VIDEO_REASON_NONE;
    std::lock_guard<std::mutex> g(p->st_mtx);
    return p->reason;
}

int video_player_get_stats(VideoPlayer *p, VideoStats *stats)
{
    PlayBackend *b;
    if (!p || !stats) return -1;
    memset(stats, 0, sizeof(*stats));
    {
        std::lock_guard<std::mutex> g(p->st_mtx);
        b = p->active;
    }
    return b ? b->stats(stats) : -1;
}

int video_player_get_info(VideoPlayer *p, VideoMediaInfo *info)
{
    if (!p || !info) return -1;
    std::lock_guard<std::mutex> g(p->st_mtx);
    if (!p->info_valid) return -1;
    *info = p->info;
    return 0;
}

int video_player_check(const VideoPlayerConfig *cfg, const VideoMediaInfo *info,
                       VideoBackend *backend, VideoReason *reason)
{
    VideoBackend kind = VIDEO_BACKEND_NONE;
    VideoReason why = VIDEO_REASON_NONE;
    int detail = 0;
    int rc = -1;
    if (cfg && info)
        rc = choose_backend(cfg, info, 1, video_soft_available(), &kind, &why, &detail);
    if (backend) *backend = kind;
    if (reason) *reason = why;
    return rc;
}
