#ifndef FAKE_ENGINE_H
#define FAKE_ENGINE_H

#include <pthread.h>

#include "media_video_engine.h"

#define FAKE_LOG_MAX 64

typedef struct {
    pthread_mutex_t m;
    mv_engine_state_fn state_fn;
    mv_engine_reason_fn reason_fn;
    void *user;
    int create_calls;
    int destroy_calls;
    int open_calls;
    int play_calls;
    int pause_calls;
    int resume_calls;
    int stop_calls;
    int seek_calls;
    int show_calls;
    int hide_calls;
    int window_calls;
    int sink_calls;
    int audio_calls;
    int last_seek;
    int win[4];
    char open_log[FAKE_LOG_MAX][512];
    int open_log_n;
    char fail_substr[64];
    int fail_reason;
    int open_delay_ms;
    int duration_ms;
    int position_ms;
    int state;
    int backend;
    int make_create_fail;
} fake_engine_t;

fake_engine_t *fake_engine(void);
void fake_engine_reset(void);
void fake_engine_vtable(media_video_engine_t *e);
void fake_engine_emit_state(int state);
void fake_engine_emit_reason(int reason, int detail);
const char *fake_engine_last_open(void);

#endif
