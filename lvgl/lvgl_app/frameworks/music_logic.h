#ifndef MUSIC_LOGIC_H
#define MUSIC_LOGIC_H

#include <stdbool.h>
#include <stdint.h>

#include "hcn_music_mw.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*music_logic_listener_t)(hcn_music_mw_event_t ev, int32_t arg);

int music_logic_open(void);
void music_logic_close(void);
bool music_logic_is_open(void);
void music_logic_poll(void);

hcn_music_mw_t *music_logic_handle(void);
hcn_music_mw_query_t *music_logic_queue(void);

void music_logic_add_listener(music_logic_listener_t cb);
void music_logic_clear_listeners(void);

const hcn_music_mw_status_t *music_logic_status(void);
int music_logic_device_count(void);
bool music_logic_device(int index, hcn_music_mw_device_t *out);

#ifdef __cplusplus
}
#endif
#endif
