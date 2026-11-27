#include "hal_music.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static volatile int g_finished;
static volatile int g_error;
static volatile int g_pos;

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

static long g_t0;

static void on_event(hal_music_event_t ev, int32_t arg, void* user)
{
    (void)user;
    switch (ev) {
    case HAL_MUSIC_EV_STATE:
        printf("[%6ld ms] state=%d\n", now_ms() - g_t0, arg);
        break;
    case HAL_MUSIC_EV_FINISHED:
        printf("[%6ld ms] FINISHED\n", now_ms() - g_t0);
        g_finished = 1;
        break;
    case HAL_MUSIC_EV_ERROR:
        printf("[%6ld ms] ERROR %d\n", now_ms() - g_t0, arg);
        g_error = arg;
        break;
    case HAL_MUSIC_EV_POSITION:
        g_pos = arg;
        break;
    }
    fflush(stdout);
}

int main(int argc, char** argv)
{
    hal_music_cfg_t cfg;
    hal_music_t* h;
    int err = 0;
    int limit_s = 30;
    int step = 0;
    long start;

    if (argc < 2) {
        printf("usage: %s <audio file> [max seconds]\n", argv[0]);
        return 2;
    }
    if (argc > 2) limit_s = atoi(argv[2]);

    printf("abi_ok=%d backends_built=0x%x\n", hal_music_abi_check(HAL_MUSIC_ABI_VERSION), hal_music_backends_built());

    cfg.size = sizeof(cfg);
    cfg.backend = HAL_MUSIC_BACKEND_AUTO;
    cfg.audio_dev = NULL;
    cfg.cb = on_event;
    cfg.cb_user = NULL;
    h = hal_music_open(&cfg, &err);
    if (!h) {
        printf("open failed err=%d\n", err);
        return 1;
    }
    printf("backend=%s\n", hal_music_backend_name(h));

    g_t0 = now_ms();
    err = hal_music_play(h, argv[1], 0);
    printf("play rc=%d backend=%s\n", err, hal_music_backend_name(h));
    if (err != HAL_MUSIC_OK) {
        hal_music_close(h);
        return 1;
    }

    start = now_ms();
    while (!g_finished && !g_error && (now_ms() - start) < limit_s * 1000L) {
        usleep(100000);
        long el = now_ms() - start;
        if (step == 0 && el > 3000) {
            printf("pause rc=%d pos=%d dur=%d\n", hal_music_pause(h), hal_music_position_ms(h), hal_music_duration_ms(h));
            step = 1;
        } else if (step == 1 && el > 4500) {
            printf("resume rc=%d\n", hal_music_resume(h));
            step = 2;
        } else if (step == 2 && el > 6000) {
            printf("seek rc=%d\n", hal_music_seek(h, 1000));
            step = 3;
        }
    }

    printf("result: finished=%d error=%d last_pos=%d state=%d\n", g_finished, g_error, g_pos, hal_music_state(h));
    hal_music_close(h);
    return g_finished && !g_error ? 0 : 1;
}
