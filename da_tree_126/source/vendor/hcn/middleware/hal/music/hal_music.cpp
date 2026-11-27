#include "hal_music_priv.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <new>
#include <thread>

struct hal_music;

struct tagged {
    hal_music* h;
    int be;
};

struct hal_music {
    hal_music_be_t* be[2];
    tagged tag[2];
    std::atomic<int> active;
    hal_music_event_cb_t cb;
    void* cb_user;
    std::mutex mtx;
    std::mutex wait_mtx;
    std::condition_variable wait_cv;
    std::atomic<bool> quit;
    std::thread poller;
};

static void route_event(hal_music_event_t ev, int32_t arg, void* user)
{
    tagged* t = static_cast<tagged*>(user);
    if (!t || !t->h) return;
    hal_music* h = t->h;
    if (h->active.load() != t->be) return;
    if (h->cb) h->cb(ev, arg, h->cb_user);
}

static hal_music_be_t* be_of(const hal_music* h, int idx)
{
    return (idx == 0 || idx == 1) ? h->be[idx] : nullptr;
}

static int be_play(hal_music* h, int idx, const char* path, int32_t start_ms)
{
    return idx == HAL_MUSIC_BACKEND_HW ? hal_music_hw_play(h->be[idx], path, start_ms)
                                       : hal_music_sw_play(h->be[idx], path, start_ms);
}

static int be_stop(hal_music* h, int idx)
{
    if (!h->be[idx]) return HAL_MUSIC_OK;
    return idx == HAL_MUSIC_BACKEND_HW ? hal_music_hw_stop(h->be[idx]) : hal_music_sw_stop(h->be[idx]);
}

static hal_music_state_t be_state(const hal_music* h, int idx)
{
    if (!h->be[idx]) return HAL_MUSIC_ST_IDLE;
    return idx == HAL_MUSIC_BACKEND_HW ? hal_music_hw_state(h->be[idx]) : hal_music_sw_state(h->be[idx]);
}

static void poll_loop(hal_music* h)
{
    std::unique_lock<std::mutex> lk(h->wait_mtx);
    while (!h->quit.load()) {
        h->wait_cv.wait_for(lk, std::chrono::milliseconds(250), [h] { return h->quit.load(); });
        if (h->quit.load()) break;
        int a = h->active.load();
        if (a != 0 && a != 1) continue;
        if (be_state(h, a) != HAL_MUSIC_ST_PLAYING) continue;
        int32_t pos = a == HAL_MUSIC_BACKEND_HW ? hal_music_hw_position_ms(h->be[a]) : hal_music_sw_position_ms(h->be[a]);
        if (h->cb) h->cb(HAL_MUSIC_EV_POSITION, pos, h->cb_user);
    }
}

extern "C" {

HAL_MUSIC_API int hal_music_abi_check(int header_version)
{
    return header_version == HAL_MUSIC_ABI_VERSION ? 1 : 0;
}

HAL_MUSIC_API uint32_t hal_music_backends_built(void)
{
    return (HAL_MUSIC_HW ? 1u : 0u) | 2u;
}

HAL_MUSIC_API hal_music_t* hal_music_open(const hal_music_cfg_t* cfg, int* err)
{
    int dummy = 0;
    if (!err) err = &dummy;
    if (!cfg || cfg->size < sizeof(uint32_t) + sizeof(hal_music_backend_t)) {
        *err = HAL_MUSIC_EINVAL;
        return nullptr;
    }
    hal_music_backend_t want = cfg->backend;
    if (want != HAL_MUSIC_BACKEND_HW && want != HAL_MUSIC_BACKEND_SW && want != HAL_MUSIC_BACKEND_AUTO) {
        *err = HAL_MUSIC_EINVAL;
        return nullptr;
    }
    hal_music* h = new (std::nothrow) hal_music();
    if (!h) {
        *err = HAL_MUSIC_EINVAL;
        return nullptr;
    }
    h->be[0] = h->be[1] = nullptr;
    h->tag[0].h = h->tag[1].h = h;
    h->tag[0].be = 0;
    h->tag[1].be = 1;
    h->active.store(HAL_MUSIC_BACKEND_NONE);
    h->quit.store(false);
    size_t need_cb = offsetof(hal_music_cfg_t, cb_user) + sizeof(void*);
    if (cfg->size >= need_cb) {
        h->cb = cfg->cb;
        h->cb_user = cfg->cb_user;
    } else {
        h->cb = nullptr;
        h->cb_user = nullptr;
    }

    int e = HAL_MUSIC_OK;
    if (want == HAL_MUSIC_BACKEND_HW || want == HAL_MUSIC_BACKEND_AUTO) {
        hal_music_sink_t s = {route_event, &h->tag[0]};
        h->be[0] = hal_music_hw_create(cfg, &s, &e);
        if (!h->be[0] && want == HAL_MUSIC_BACKEND_HW) {
            *err = e;
            delete h;
            return nullptr;
        }
    }
    if (want == HAL_MUSIC_BACKEND_SW || want == HAL_MUSIC_BACKEND_AUTO) {
        hal_music_sink_t s = {route_event, &h->tag[1]};
        h->be[1] = hal_music_sw_create(cfg, &s, &e);
        if (!h->be[1]) {
            hal_music_hw_destroy(h->be[0]);
            *err = e;
            delete h;
            return nullptr;
        }
    }
    h->active.store(h->be[1] ? HAL_MUSIC_BACKEND_SW : HAL_MUSIC_BACKEND_HW);
    h->poller = std::thread(poll_loop, h);
    *err = HAL_MUSIC_OK;
    return h;
}

HAL_MUSIC_API void hal_music_close(hal_music_t* h)
{
    if (!h) return;
    {
        std::lock_guard<std::mutex> lk(h->wait_mtx);
        h->quit.store(true);
    }
    h->wait_cv.notify_all();
    if (h->poller.joinable()) h->poller.join();
    h->active.store(HAL_MUSIC_BACKEND_NONE);
    hal_music_hw_destroy(h->be[0]);
    hal_music_sw_destroy(h->be[1]);
    delete h;
}

HAL_MUSIC_API int hal_music_play_on(hal_music_t* h, hal_music_backend_t backend, const char* path, int32_t start_ms)
{
    if (!h || !path || !path[0]) return HAL_MUSIC_EINVAL;
    std::lock_guard<std::mutex> lk(h->mtx);
    int order[2];
    int n = 0;
    if (backend == HAL_MUSIC_BACKEND_AUTO) {
        if (h->be[0]) order[n++] = 0;
        if (h->be[1]) order[n++] = 1;
    } else if (backend == HAL_MUSIC_BACKEND_HW || backend == HAL_MUSIC_BACKEND_SW) {
        if (!h->be[backend]) return HAL_MUSIC_ENOTSUP;
        order[n++] = backend;
    } else {
        return HAL_MUSIC_EINVAL;
    }
    if (n == 0) return HAL_MUSIC_ENOTSUP;
    int rc = HAL_MUSIC_ENOTSUP;
    for (int i = 0; i < n; i++) {
        int other = order[i] ^ 1;
        be_stop(h, other);
        h->active.store(order[i]);
        rc = be_play(h, order[i], path, start_ms);
        if (rc == HAL_MUSIC_OK) return rc;
        be_stop(h, order[i]);
    }
    return rc;
}

HAL_MUSIC_API int hal_music_play(hal_music_t* h, const char* path, int32_t start_ms)
{
    return hal_music_play_on(h, HAL_MUSIC_BACKEND_AUTO, path, start_ms);
}

HAL_MUSIC_API int hal_music_pause(hal_music_t* h)
{
    if (!h) return HAL_MUSIC_EINVAL;
    std::lock_guard<std::mutex> lk(h->mtx);
    int a = h->active.load();
    if (!be_of(h, a)) return HAL_MUSIC_ESTATE;
    return a == HAL_MUSIC_BACKEND_HW ? hal_music_hw_pause(h->be[a]) : hal_music_sw_pause(h->be[a]);
}

HAL_MUSIC_API int hal_music_resume(hal_music_t* h)
{
    if (!h) return HAL_MUSIC_EINVAL;
    std::lock_guard<std::mutex> lk(h->mtx);
    int a = h->active.load();
    if (!be_of(h, a)) return HAL_MUSIC_ESTATE;
    return a == HAL_MUSIC_BACKEND_HW ? hal_music_hw_resume(h->be[a]) : hal_music_sw_resume(h->be[a]);
}

HAL_MUSIC_API int hal_music_stop(hal_music_t* h)
{
    if (!h) return HAL_MUSIC_EINVAL;
    std::lock_guard<std::mutex> lk(h->mtx);
    int a = h->active.load();
    if (!be_of(h, a)) return HAL_MUSIC_OK;
    return be_stop(h, a);
}

HAL_MUSIC_API int hal_music_seek(hal_music_t* h, int32_t position_ms)
{
    if (!h || position_ms < 0) return HAL_MUSIC_EINVAL;
    std::lock_guard<std::mutex> lk(h->mtx);
    int a = h->active.load();
    if (!be_of(h, a)) return HAL_MUSIC_ESTATE;
    return a == HAL_MUSIC_BACKEND_HW ? hal_music_hw_seek(h->be[a], position_ms) : hal_music_sw_seek(h->be[a], position_ms);
}

HAL_MUSIC_API hal_music_state_t hal_music_state(const hal_music_t* h)
{
    if (!h) return HAL_MUSIC_ST_IDLE;
    int a = h->active.load();
    return be_of(h, a) ? be_state(h, a) : HAL_MUSIC_ST_IDLE;
}

HAL_MUSIC_API int32_t hal_music_position_ms(const hal_music_t* h)
{
    if (!h) return 0;
    int a = h->active.load();
    if (!be_of(h, a)) return 0;
    return a == HAL_MUSIC_BACKEND_HW ? hal_music_hw_position_ms(h->be[a]) : hal_music_sw_position_ms(h->be[a]);
}

HAL_MUSIC_API int32_t hal_music_duration_ms(const hal_music_t* h)
{
    if (!h) return -1;
    int a = h->active.load();
    if (!be_of(h, a)) return -1;
    return a == HAL_MUSIC_BACKEND_HW ? hal_music_hw_duration_ms(h->be[a]) : hal_music_sw_duration_ms(h->be[a]);
}

HAL_MUSIC_API hal_music_backend_t hal_music_backend(const hal_music_t* h)
{
    if (!h) return HAL_MUSIC_BACKEND_NONE;
    int a = h->active.load();
    return be_of(h, a) ? (hal_music_backend_t)a : HAL_MUSIC_BACKEND_NONE;
}

HAL_MUSIC_API const char* hal_music_backend_name(const hal_music_t* h)
{
    switch (hal_music_backend(h)) {
    case HAL_MUSIC_BACKEND_HW: return "hw";
    case HAL_MUSIC_BACKEND_SW: return "sw";
    default:                   return "none";
    }
}

}
