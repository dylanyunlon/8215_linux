#ifndef MUSIC_ADAPTER_H
#define MUSIC_ADAPTER_H

#include <stdbool.h>
#include "music_app.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef music_app_ui_callback_t MusicAdapterEventHook;

void music_adapter_add_event_hook(MusicAdapterEventHook hook);
void music_adapter_clear_event_hooks(void);

int  music_adapter_init(void);
void music_adapter_deinit(void);
bool music_adapter_is_ready(void);

void music_adapter_poll(void);

#ifdef __cplusplus
}
#endif
#endif
