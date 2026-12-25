
#include "music_player.h"
#include "atcmediaplayer.h"

#ifdef USE_SOFT_PLAYER
#include "hcn_audio/audio/GaplessTransport.h"
#include "hcn_audio/sdk/constants.h"
using GaplessTransport = hcnau::core::audio::GaplessTransport;
using PlaybackState    = hcnau::core::sdk::PlaybackState;
using StreamState      = hcnau::core::sdk::StreamState;
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
#include <mutex>
#include <pthread.h>
#include <unistd.h>
#include <ctime>
#include <string>
#include <type_traits>
#include <utility>

namespace hwapi {
template <typename P>
auto can_play_path(int) -> decltype(std::declval<P &>().play(std::declval<const std::string &>()),
                                    std::true_type());
template <typename P>
std::false_type can_play_path(...);
}
typedef decltype(hwapi::can_play_path<MediaPlayer>(0)) HwPlayPathSupport;
static const bool kHwPlaysFile = HwPlayPathSupport::value;

template <typename P>
static inline void hw_play_path(P *p, const std::string &path, std::true_type) { p->play(path); }
template <typename P>
static inline void hw_play_path(P *, const std::string &, std::false_type) {}

// DA msdkclient flavour: MediaPlayer::openUri(const char *) + play()
namespace hwapi {
template <typename P>
auto can_open_uri(int) -> decltype(std::declval<P &>().openUri(static_cast<const char *>(0)),
                                   std::true_type());
template <typename P>
std::false_type can_open_uri(...);
}
typedef decltype(hwapi::can_open_uri<MediaPlayer>(0)) HwOpenUriSupport;
static const bool kHwOpenUri = HwOpenUriSupport::value;

namespace hwapi {
template <typename P>
auto can_reset(int) -> decltype(std::declval<P &>().reset(), std::true_type());
template <typename P>
std::false_type can_reset(...);
}
typedef decltype(hwapi::can_reset<MediaPlayer>(0)) HwResetSupport;

namespace hwapi {
template <typename P>
auto can_get_duration(int) -> decltype(std::declval<P &>().getDuration(), std::true_type());
template <typename P>
std::false_type can_get_duration(...);
template <typename P>
auto can_info_cb(int) -> decltype(std::declval<P &>().setInfoCallback(
                                      static_cast<void (*)(int, int, void *)>(0),
                                      static_cast<void *>(0)),
                                  std::true_type());
template <typename P>
std::false_type can_info_cb(...);
}
typedef decltype(hwapi::can_get_duration<MediaPlayer>(0)) HwDurationSupport;
typedef decltype(hwapi::can_info_cb<MediaPlayer>(0)) HwInfoCbSupport;

static const int kHwInfoFileSeekNotSupported = 0;
static const int kHwInfoSeekComplete = 3;
static const long long kHwSeekCompleteWaitMs = 3000;

template <typename P>
static inline long long hw_duration_ms(P *p, std::true_type)
{
    long long us = (long long)p->getDuration();
    return us > 0 ? us / 1000 : 0;
}
template <typename P>
static inline long long hw_duration_ms(P *, std::false_type) { return 0; }

template <typename P>
static inline void hw_set_info_cb(P *p, void (*cb)(int, int, void *), void *ud, std::true_type)
{ p->setInfoCallback(cb, ud); }
template <typename P>
static inline void hw_set_info_cb(P *, void (*)(int, int, void *), void *, std::false_type) {}

template <typename P>
static inline void hw_reset(P *p, std::true_type) { p->reset(); }
template <typename P>
static inline void hw_reset(P *, std::false_type) {}

// returns true if the hardware player accepted the file and started it
template <typename P>
static inline bool hw_open_play(P *p, const std::string &path, std::true_type)
{
    hw_reset(p, HwResetSupport());
    if (p->openUri(path.c_str())) {
        p->play();
        return true;
    }
    hw_reset(p, HwResetSupport());
    if (p->openUri(("file://" + path).c_str())) {
        p->play();
        return true;
    }
    return false;
}
template <typename P>
static inline bool hw_open_play(P *, const std::string &, std::false_type) { return false; }

static bool hw_decoder_requested()
{
    const char *e = getenv("HCN_MUSIC_DECODER");   // "hw" -> try hardware, anything else -> soft
    return e && strcmp(e, "hw") == 0;
}

#define PREVIOUS_GRACE_PERIOD 2.0


struct MusicPlayerContext {
    MediaPlayer         *player;
    bool                 player_ready;

    bool                 use_soft;
#ifdef USE_SOFT_PLAYER
    GaplessTransport    *transport;
#else
    void                *transport;
#endif

    std::vector<TrackRef>  playlist;
    int                    current_index;
    int                    next_index;

    std::vector<int>       shuffle_pool;

    PlayerState          state;
    PlayMode             mode;

    on_state_changed_fn    state_cb;
    void                  *state_cb_data;
    on_track_changed_fn    track_cb;
    void                  *track_cb_data;
    on_position_changed_fn position_cb;
    void                  *position_cb_data;

    pthread_t            poll_thread;
    bool                 poll_running;

    /* HW decode position is a local clock: the vendor getPosition() is a
     * blocking IPC (msdkclient sendAndWait) and must never be polled. */
    long long            hw_base_ms;     /* position at the last anchor        */
    long long            hw_anchor_ms;   /* CLOCK_MONOTONIC ms, 0 = clock stopped */
    long long            hw_ignore_stopped_until;
    long long            hw_dur_ms;
    long long            hw_seek_until;
    bool                 hw_seek_unsupported;

    std::recursive_mutex  mtx;
    std::mutex            hw_ipc_mtx;
};

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL + 1;
}

/* caller holds ctx->mtx */
static int hw_clock_pos(const MusicPlayerContext *ctx)
{
    long long v = ctx->hw_base_ms;
    if (ctx->hw_anchor_ms) v += mono_ms() - ctx->hw_anchor_ms;
    if (ctx->hw_dur_ms > 0 && v > ctx->hw_dur_ms) v = ctx->hw_dur_ms;
    return v < 0 ? 0 : (int)v;
}
static void hw_clock_start(MusicPlayerContext *ctx, long long base)
{ ctx->hw_base_ms = base; ctx->hw_anchor_ms = mono_ms(); }
static void hw_clock_freeze(MusicPlayerContext *ctx)
{ ctx->hw_base_ms = hw_clock_pos(ctx); ctx->hw_anchor_ms = 0; }
static void hw_clock_reset(MusicPlayerContext *ctx)
{ ctx->hw_base_ms = 0; ctx->hw_anchor_ms = 0; ctx->hw_seek_until = 0; }


static void media_state_callback_wrapper(int new_state, void *user_data)
{
    MusicPlayerContext *ctx = (MusicPlayerContext *)user_data;
    if (!ctx) return;

    PlayerState s;
    on_state_changed_fn cb;
    void *data;

    {
        std::lock_guard<std::recursive_mutex> lock(ctx->mtx);

        switch (new_state) {
        case MediaPlayer::PlayingState:
            ctx->state = PLAYER_STATE_PLAYING;
            ctx->hw_ignore_stopped_until = 0;
            if (!ctx->hw_anchor_ms && !ctx->hw_seek_until) ctx->hw_anchor_ms = mono_ms();
            break;
        case MediaPlayer::PausedState:
            ctx->state = PLAYER_STATE_PAUSED;
            hw_clock_freeze(ctx);
            break;
        case MediaPlayer::StoppedState:
            if (ctx->hw_ignore_stopped_until && mono_ms() < ctx->hw_ignore_stopped_until) {
                printf("[MusicPlayer] hw state callback: Stopped ignored (track switch)\n");
                return;
            }
            ctx->state = PLAYER_STATE_STOPPED;
            hw_clock_reset(ctx);
            break;
        case MediaPlayer::ErrorState:
            ctx->state = PLAYER_STATE_ERROR;
            hw_clock_reset(ctx);
            break;
        }
        printf("[MusicPlayer] hw state callback: %d (0=Paused 1=Playing 2=Stopped 3=Error)\n", new_state);

        s = ctx->state;
        cb = ctx->state_cb;
        data = ctx->state_cb_data;
    }

    if (cb) cb(s, data);
}

static void media_info_callback_wrapper(int info_type, int extra, void *user_data)
{
    MusicPlayerContext *ctx = (MusicPlayerContext *)user_data;
    if (!ctx) return;

    std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
    if (info_type == kHwInfoSeekComplete) {
        if (ctx->hw_seek_until) {
            ctx->hw_seek_until = 0;
            if (ctx->state == PLAYER_STATE_PLAYING) hw_clock_start(ctx, ctx->hw_base_ms);
        }
        printf("[MusicPlayer] hw seek complete at %lld ms\n", ctx->hw_base_ms);
    } else if (info_type == kHwInfoFileSeekNotSupported) {
        ctx->hw_seek_unsupported = true;
        printf("[MusicPlayer] hw file seek not supported\n");
    } else {
        printf("[MusicPlayer] hw info: %d extra %d\n", info_type, extra);
    }
}


#ifdef USE_SOFT_PLAYER
static void on_transport_playback_state(MusicPlayerContext *ctx, PlaybackState ps)
{
    if (!ctx) return;

    PlayerState s;
    on_state_changed_fn cb;
    void *data;

    {
        std::lock_guard<std::recursive_mutex> lock(ctx->mtx);

        switch (ps) {
        case PlaybackState::Playing:  s = PLAYER_STATE_PLAYING; break;
        case PlaybackState::Paused:   s = PLAYER_STATE_PAUSED;  break;
        case PlaybackState::Stopped:  s = PLAYER_STATE_STOPPED; break;
        default:                      s = PLAYER_STATE_IDLE;    break;
        }

        ctx->state = s;
        cb = ctx->state_cb;
        data = ctx->state_cb_data;
    }

    if (cb) cb(s, data);
}

static void on_transport_stream_state(MusicPlayerContext *ctx, StreamState ss, const std::string& uri)
{
    if (!ctx) return;

    if (ss == StreamState::Playing) {
        on_track_changed_fn tcb = nullptr;
        void *tdata = nullptr;
        int new_idx = -1;

        {
            std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
            if (ctx->next_index >= 0 &&
                ctx->next_index < (int)ctx->playlist.size())
            {
                if (uri == ctx->playlist[ctx->next_index].filepath) {
                    ctx->current_index = ctx->next_index;
                    ctx->next_index = -1;
                    new_idx = ctx->current_index;
                    tcb = ctx->track_cb;
                    tdata = ctx->track_cb_data;
                }
            }
        }

        if (tcb && new_idx >= 0) {
            printf("[MusicPlayer] Gapless transition → [%d/%d]: %s\n",
                   new_idx + 1, (int)ctx->playlist.size(), uri.c_str());
            tcb(new_idx, NULL, tdata);
        }
    }
    else if (ss == StreamState::Finished) {
        printf("[MusicPlayer] Track finished: %s, signaling STOPPED to upper layer\n", uri.c_str());
        on_state_changed_fn cb;
        void *data;
        {
            std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
            ctx->state = PLAYER_STATE_TRACK_FINISHED;
            cb = ctx->state_cb;
            data = ctx->state_cb_data;
        }
        if (cb) cb(PLAYER_STATE_TRACK_FINISHED, data);
    }
    else if (ss == StreamState::AlmostDone) {
        std::lock_guard<std::recursive_mutex> lock(ctx->mtx);

        int count = (int)ctx->playlist.size();
        if (count <= 0) return;

        int next = -1;
        switch (ctx->mode) {
        case PLAY_MODE_REPEAT_ONE:
            next = ctx->current_index;
            break;
        case PLAY_MODE_SEQUENTIAL:
            next = ctx->current_index + 1;
            if (next >= count) next = -1;
            break;
        case PLAY_MODE_REPEAT_ALL:
            next = (ctx->current_index + 1) % count;
            break;
        case PLAY_MODE_SHUFFLE:
            return;
        }

        if (next >= 0 && next < count && ctx->transport) {
            ctx->next_index = next;
            printf("[MusicPlayer] Preparing next track [%d]: %s\n",
                   next, ctx->playlist[next].filepath);
            ctx->transport->PrepareNextTrack(std::string(ctx->playlist[next].filepath));
        }
    }
}
#endif


static void rebuild_shuffle_pool(MusicPlayerContext *ctx)
{
    int n = (int)ctx->playlist.size();
    ctx->shuffle_pool.resize(n);
    for (int i = 0; i < n; i++)
        ctx->shuffle_pool[i] = i;
}

static int shuffle_pool_pick_next(MusicPlayerContext *ctx)
{
    if (ctx->shuffle_pool.empty()) {
        rebuild_shuffle_pool(ctx);
    }
    if (ctx->shuffle_pool.empty()) return 0;

    int pick = rand() % (int)ctx->shuffle_pool.size();
    int result = ctx->shuffle_pool[pick];

    ctx->shuffle_pool[pick] = ctx->shuffle_pool.back();
    ctx->shuffle_pool.pop_back();

    return result;
}

static void generate_shuffle(MusicPlayerContext *ctx)
{
    srand((unsigned)time(NULL));
    rebuild_shuffle_pool(ctx);
}


static void *position_poll_func(void *arg)
{
    MusicPlayerContext *ctx = (MusicPlayerContext *)arg;

    while (ctx->poll_running) {
        usleep(100000);

        on_position_changed_fn cb = nullptr;
        void *data = nullptr;
        int pos = 0;
        int dur = -1;

        {
            std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
            if (ctx->state == PLAYER_STATE_PLAYING && ctx->player_ready && ctx->position_cb) {
                if (ctx->use_soft) {
#ifdef USE_SOFT_PLAYER
                    if (ctx->transport) {
                        pos = (int)(ctx->transport->Position() * 1000.0);
                        double d = ctx->transport->GetDuration();
                        if (d > 0.0) dur = (int)(d * 1000.0);
                    }
#endif
                } else {
                    if (ctx->hw_seek_until && mono_ms() >= ctx->hw_seek_until) {
                        ctx->hw_seek_until = 0;
                        hw_clock_start(ctx, ctx->hw_base_ms);
                    }
                    pos = hw_clock_pos(ctx);   /* local clock, no IPC */
                    if (ctx->hw_dur_ms > 0) dur = (int)ctx->hw_dur_ms;
                }
                cb = ctx->position_cb;
                data = ctx->position_cb_data;
            }
        }

        if (cb) cb(pos, dur, data);
    }
    return NULL;
}


extern "C" {

static bool ensure_soft_transport(MusicPlayerContext *ctx)
{
#ifdef USE_SOFT_PLAYER
    if (!ctx->transport) {
        ctx->transport = new (std::nothrow) GaplessTransport();
        if (!ctx->transport) return false;
        ctx->transport->SetPlaybackStateCb(
            [ctx](PlaybackState ps) { on_transport_playback_state(ctx, ps); });
        ctx->transport->SetStreamStateCb(
            [ctx](StreamState ss, const std::string &uri) { on_transport_stream_state(ctx, ss, uri); });
    }
    ctx->use_soft = true;
    return true;
#else
    (void)ctx; return false;
#endif
}

MusicPlayerContext *music_player_create(void)
{
    MusicPlayerContext *ctx = new (std::nothrow) MusicPlayerContext();
    if (!ctx) return NULL;

    ctx->player = NULL;
    ctx->player_ready = false;
    ctx->use_soft = false;
    ctx->transport = nullptr;
    ctx->current_index = -1;
    ctx->next_index = -1;
    ctx->state = PLAYER_STATE_IDLE;
    ctx->mode = PLAY_MODE_SEQUENTIAL;
    ctx->state_cb = NULL;
    ctx->state_cb_data = NULL;
    ctx->track_cb = NULL;
    ctx->track_cb_data = NULL;
    ctx->position_cb = NULL;
    ctx->position_cb_data = NULL;
    ctx->poll_running = false;
    ctx->poll_thread = 0;
    ctx->hw_base_ms = 0;
    ctx->hw_anchor_ms = 0;
    ctx->hw_ignore_stopped_until = 0;
    ctx->hw_dur_ms = 0;
    ctx->hw_seek_until = 0;
    ctx->hw_seek_unsupported = false;

    bool hw_ok = (kHwPlaysFile || kHwOpenUri) && hw_decoder_requested();
    ctx->player = hw_ok ? new (std::nothrow) MediaPlayer() : NULL;
    if (ctx->player && ctx->player->setup()) {
        ctx->player->setStateCallback(media_state_callback_wrapper, ctx);
        hw_set_info_cb(ctx->player, media_info_callback_wrapper, ctx, HwInfoCbSupport());
        ctx->player_ready = true;
        ctx->use_soft = false;
        printf("[MusicPlayer] Created with hardware decoder (MediaPlayer)\n");
    } else {
        if (hw_ok) fprintf(stderr, "[MusicPlayer] MediaPlayer setup failed, falling back to soft decoder\n");
        delete ctx->player;
        ctx->player = NULL;

#ifdef USE_SOFT_PLAYER
        ctx->transport = new GaplessTransport();
        if (!ctx->transport) {
            fprintf(stderr, "[MusicPlayer] GaplessTransport creation failed!\n");
            delete ctx;
            return NULL;
        }

        ctx->transport->SetPlaybackStateCb(
            [ctx](PlaybackState ps) { on_transport_playback_state(ctx, ps); });
        ctx->transport->SetStreamStateCb(
            [ctx](StreamState ss, const std::string& uri) { on_transport_stream_state(ctx, ss, uri); });

        ctx->use_soft = true;
        ctx->player_ready = true;
        printf("[MusicPlayer] Created with soft decoder\n");
#else
        ctx->use_soft = false;
        ctx->player_ready = false;
        printf("[MusicPlayer] No soft decoder available, UI-only mode\n");
#endif
    }

    ctx->poll_running = true;
    pthread_create(&ctx->poll_thread, NULL, position_poll_func, ctx);

    return ctx;
}

void music_player_destroy(MusicPlayerContext *ctx)
{
    if (!ctx) return;

    ctx->poll_running = false;
    if (ctx->poll_thread) {
        pthread_join(ctx->poll_thread, NULL);
    }

    if (ctx->use_soft) {
#ifdef USE_SOFT_PLAYER
        if (ctx->transport) {
            ctx->transport->Stop();
            delete ctx->transport;
            ctx->transport = nullptr;
        }
#endif
        if (ctx->player) { delete ctx->player; ctx->player = NULL; }
    } else if (ctx->player) {
        std::lock_guard<std::mutex> ipc(ctx->hw_ipc_mtx);
        if (ctx->state == PLAYER_STATE_PLAYING ||
            ctx->state == PLAYER_STATE_PAUSED) {
            ctx->player->stop();
        }
        delete ctx->player;
        ctx->player = NULL;
    }

    delete ctx;
    printf("[MusicPlayer] Destroyed\n");
}

int music_player_set_playlist_refs(MusicPlayerContext *ctx,
                                   const TrackRef *refs, int count)
{
    if (!ctx) return -1;

    std::lock_guard<std::recursive_mutex> lock(ctx->mtx);

    if (!refs || count <= 0) {
        ctx->playlist.clear();
        ctx->current_index = -1;
        ctx->state = PLAYER_STATE_IDLE;
        printf("[MusicPlayer] Playlist cleared\n");
        return 0;
    }

    int playing_uid = -1;
    if (ctx->current_index >= 0 &&
        ctx->current_index < (int)ctx->playlist.size()) {
        playing_uid = ctx->playlist[ctx->current_index].uid;
    }

    ctx->playlist.assign(refs, refs + count);

    int restored = -1;
    if (playing_uid >= 0) {
        for (int i = 0; i < count; i++) {
            if (refs[i].uid == playing_uid) {
                restored = i;
                break;
            }
        }
    }

    if (restored >= 0) {
        ctx->current_index = restored;
        printf("[MusicPlayer] Playlist set: %d tracks, %.1f KB (hot idx=%d)\n",
               count, (double)ctx->playlist.size() * sizeof(TrackRef) / 1024.0,
               restored);
    } else {
        ctx->current_index = -1;
        ctx->state = PLAYER_STATE_IDLE;
        printf("[MusicPlayer] Playlist set: %d tracks, %.1f KB\n",
               count, (double)ctx->playlist.size() * sizeof(TrackRef) / 1024.0);
    }

    generate_shuffle(ctx);

    return 0;
}

int music_player_set_playlist(MusicPlayerContext *ctx, const MusicList *list)
{
    if (!ctx || !list || list->count <= 0) return -1;

    std::vector<TrackRef> refs(list->count);
    for (int i = 0; i < list->count; i++) {
        refs[i].uid = list->items[i].uid;
        strncpy(refs[i].filepath, list->items[i].filepath,
                sizeof(refs[i].filepath) - 1);
        refs[i].filepath[sizeof(refs[i].filepath) - 1] = '\0';
    }

    return music_player_set_playlist_refs(ctx, refs.data(), (int)refs.size());
}

int music_player_get_playlist_count(MusicPlayerContext *ctx)
{
    return ctx ? (int)ctx->playlist.size() : 0;
}

const TrackRef *music_player_get_track_ref(MusicPlayerContext *ctx, int index)
{
    if (!ctx || index < 0 || index >= (int)ctx->playlist.size()) return NULL;
    return &ctx->playlist[index];
}

const MusicInfo *music_player_get_track_info(MusicPlayerContext *ctx, int index)
{
    (void)ctx; (void)index;
    return NULL;
}

int music_player_get_current_index(MusicPlayerContext *ctx)
{
    return ctx ? ctx->current_index : -1;
}

int music_player_play(MusicPlayerContext *ctx, int index)
{
    if (!ctx || !ctx->player_ready) return -1;

    std::unique_lock<std::mutex> ipc(ctx->hw_ipc_mtx, std::defer_lock);
    if (!ctx->use_soft) ipc.lock();

    std::unique_lock<std::recursive_mutex> lock(ctx->mtx);

    if (index == -1) {
        if (ctx->current_index >= 0 && ctx->state == PLAYER_STATE_PAUSED) {
            if (ctx->use_soft) {
#ifdef USE_SOFT_PLAYER
                if (ctx->transport) ctx->transport->Resume();
#endif
            } else {
                MediaPlayer *p = ctx->player;
                lock.unlock();
                p->resume();
                lock.lock();
                if (!ctx->hw_seek_until) hw_clock_start(ctx, ctx->hw_base_ms);
            }
            ctx->state = PLAYER_STATE_PLAYING;

            PlayerState s = ctx->state;
            on_state_changed_fn scb = ctx->state_cb;
            void *sdata = ctx->state_cb_data;
            lock.unlock();
            if (scb) scb(s, sdata);
            return 0;
        }
        index = (ctx->current_index >= 0) ? ctx->current_index : 0;
    }

    if (index < 0 || index >= (int)ctx->playlist.size()) {
        return -1;
    }

    ctx->current_index = index;
    ctx->next_index = -1;
    std::string path(ctx->playlist[index].filepath);
    int total = (int)ctx->playlist.size();

    printf("[MusicPlayer] Playing [%d/%d]: %s (%s)\n",
           index + 1, total, path.c_str(),
           ctx->use_soft ? "gapless" : "hw");

    if (!ctx->use_soft) {
        MediaPlayer *p = ctx->player;
        ctx->hw_ignore_stopped_until = mono_ms() + 1500;
        ctx->hw_dur_ms = 0;
        ctx->hw_seek_until = 0;
        ctx->hw_seek_unsupported = false;
        lock.unlock();
        bool ok;
        if (kHwOpenUri) ok = hw_open_play(p, path, HwOpenUriSupport());
        else { hw_play_path(p, path, HwPlayPathSupport()); ok = true; }
        long long dur_ms = 0;
        if (!ok) {
            fprintf(stderr, "[MusicPlayer] hw openUri failed for %s, switching to soft decoder\n", path.c_str());
            p->stop();
        } else {
            dur_ms = hw_duration_ms(p, HwDurationSupport());
        }
        lock.lock();
        if (!ok) {
            ensure_soft_transport(ctx);
        } else {
            printf("[MusicPlayer] hw openUri+play issued: %s\n", path.c_str());
            hw_clock_reset(ctx);
            ctx->hw_dur_ms = dur_ms;
            printf("[MusicPlayer] hw duration: %lld ms\n", dur_ms);
        }
    }
    if (ctx->use_soft) {
#ifdef USE_SOFT_PLAYER
        if (ctx->transport) {
            ctx->transport->Start(path);
        }
#endif
    }
    ctx->state = PLAYER_STATE_PLAYING;

    on_track_changed_fn tcb = ctx->track_cb;
    void *tdata = ctx->track_cb_data;
    on_state_changed_fn scb = ctx->state_cb;
    void *sdata = ctx->state_cb_data;

    lock.unlock();

    if (scb) scb(PLAYER_STATE_PLAYING, sdata);
    if (tcb) tcb(index, NULL, tdata);

    return 0;
}

int music_player_pause(MusicPlayerContext *ctx)
{
    if (!ctx || !ctx->player_ready) return -1;

    std::unique_lock<std::mutex> ipc(ctx->hw_ipc_mtx, std::defer_lock);
    if (!ctx->use_soft) ipc.lock();

    std::unique_lock<std::recursive_mutex> lock(ctx->mtx);
    if (ctx->state != PLAYER_STATE_PLAYING) return 0;

    if (ctx->use_soft) {
#ifdef USE_SOFT_PLAYER
        if (ctx->transport) ctx->transport->Pause();
#endif
        ctx->state = PLAYER_STATE_PAUSED;
        return 0;
    }

    MediaPlayer *p = ctx->player;
    lock.unlock();
    p->pause();
    lock.lock();
    if (ctx->state == PLAYER_STATE_PLAYING) {
        hw_clock_freeze(ctx);
        ctx->state = PLAYER_STATE_PAUSED;
    }
    return 0;
}

int music_player_resume(MusicPlayerContext *ctx)
{
    if (!ctx || !ctx->player_ready) return -1;

    std::unique_lock<std::mutex> ipc(ctx->hw_ipc_mtx, std::defer_lock);
    if (!ctx->use_soft) ipc.lock();

    std::unique_lock<std::recursive_mutex> lock(ctx->mtx);
    if (ctx->state != PLAYER_STATE_PAUSED) return 0;

    if (ctx->use_soft) {
#ifdef USE_SOFT_PLAYER
        if (ctx->transport) ctx->transport->Resume();
#endif
        ctx->state = PLAYER_STATE_PLAYING;
        return 0;
    }

    MediaPlayer *p = ctx->player;
    lock.unlock();
    p->resume();
    lock.lock();
    if (ctx->state == PLAYER_STATE_PAUSED) {
        if (!ctx->hw_seek_until) hw_clock_start(ctx, ctx->hw_base_ms);
        ctx->state = PLAYER_STATE_PLAYING;
    }
    return 0;
}

int music_player_stop(MusicPlayerContext *ctx)
{
    if (!ctx || !ctx->player_ready) return -1;

    if (ctx->use_soft) {
#ifdef USE_SOFT_PLAYER
        if (ctx->transport) ctx->transport->Stop();
#endif
    } else {
        std::lock_guard<std::mutex> ipc(ctx->hw_ipc_mtx);
        ctx->player->stop();
    }

    std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
    ctx->state = PLAYER_STATE_STOPPED;
    hw_clock_reset(ctx);
    return 0;
}

int music_player_next(MusicPlayerContext *ctx)
{
    if (!ctx || ctx->playlist.empty()) return -1;

    int next;
    bool at_end = false;
    {
        std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
        next = ctx->current_index;
        int count = (int)ctx->playlist.size();

        switch (ctx->mode) {
        case PLAY_MODE_REPEAT_ONE:
            break;
        case PLAY_MODE_SEQUENTIAL:
            next++;
            if (next >= count) {
                at_end = true;
            }
            break;
        case PLAY_MODE_REPEAT_ALL:
            next = (next + 1) % count;
            break;
        case PLAY_MODE_SHUFFLE:
            next = shuffle_pool_pick_next(ctx);
            break;
        }
    }

    if (at_end) return music_player_stop(ctx);

    return music_player_play(ctx, next);
}

int music_player_prev(MusicPlayerContext *ctx)
{
    if (!ctx || ctx->playlist.empty()) return -1;


    int prev;
    {
        std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
        prev = ctx->current_index - 1;
        if (prev < 0) prev = (int)ctx->playlist.size() - 1;
    }

    return music_player_play(ctx, prev);
}

int music_player_seek(MusicPlayerContext *ctx, int position_ms)
{
    if (!ctx || !ctx->player_ready) return -1;

    if (ctx->use_soft) {
        std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
#ifdef USE_SOFT_PLAYER
        if (ctx->transport) {
            ctx->transport->SetPosition((double)position_ms / 1000.0);
        }
#endif
        return 0;
    }

    std::lock_guard<std::mutex> ipc(ctx->hw_ipc_mtx);
    {
        std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
        if (ctx->hw_seek_unsupported) {
            printf("[MusicPlayer] hw seek to %d ms refused: file seek not supported\n", position_ms);
            return -1;
        }
        if (position_ms < 0) position_ms = 0;
        if (ctx->hw_dur_ms > 0 && position_ms > ctx->hw_dur_ms) position_ms = (int)ctx->hw_dur_ms;
    }
    ctx->player->seek((double)position_ms);
    std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
    ctx->hw_base_ms = position_ms;
    ctx->hw_anchor_ms = 0;
    ctx->hw_seek_until = mono_ms() + kHwSeekCompleteWaitMs;
    printf("[MusicPlayer] hw seek to %d ms issued\n", position_ms);
    return 0;
}

void music_player_set_mode(MusicPlayerContext *ctx, PlayMode mode)
{
    if (!ctx) return;
    std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
    ctx->mode = mode;
    if (mode == PLAY_MODE_SHUFFLE)
        generate_shuffle(ctx);
}

PlayMode music_player_get_mode(MusicPlayerContext *ctx)
{
    return ctx ? ctx->mode : PLAY_MODE_SEQUENTIAL;
}

PlayerState music_player_get_state(MusicPlayerContext *ctx)
{
    if (!ctx) return PLAYER_STATE_IDLE;
    std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
    return ctx->state;
}

int music_player_get_position(MusicPlayerContext *ctx)
{
    if (!ctx || !ctx->player_ready) return 0;
    if (ctx->use_soft) {
#ifdef USE_SOFT_PLAYER
        return ctx->transport ? (int)(ctx->transport->Position() * 1000.0) : 0;
#else
        return 0;
#endif
    }
    std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
    return hw_clock_pos(ctx);   /* never call vendor getPosition(): blocking IPC */
}

void music_player_set_state_callback(MusicPlayerContext *ctx,
                                     on_state_changed_fn cb, void *user_data)
{
    if (!ctx) return;
    std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
    ctx->state_cb = cb;
    ctx->state_cb_data = user_data;
}

void music_player_set_track_callback(MusicPlayerContext *ctx,
                                     on_track_changed_fn cb, void *user_data)
{
    if (!ctx) return;
    std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
    ctx->track_cb = cb;
    ctx->track_cb_data = user_data;
}

void music_player_set_position_callback(MusicPlayerContext *ctx,
                                        on_position_changed_fn cb, void *user_data)
{
    if (!ctx) return;
    std::lock_guard<std::recursive_mutex> lock(ctx->mtx);
    ctx->position_cb = cb;
    ctx->position_cb_data = user_data;
}

}