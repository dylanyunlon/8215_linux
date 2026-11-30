#ifndef FAKE_MUSIC_APP_H
#define FAKE_MUSIC_APP_H

#include "music_app.h"

typedef struct {
    int init_calls, init_rc, deinit_calls, save_calls, restore_calls;
    int acc_off, acc_on, rescan_calls;
    int pause_calls, resume_calls, stop_calls, toggle_calls, next_calls, prev_calls;
    int last_play, last_seek, last_mode;
    int locked, cur_idx, playlist_count, dev_count, is_fav;
    int switch_calls, last_switch, fwd, bwd, restore_full, extract_calls, toggle_fav_calls;
} fake_counters_t;

extern fake_counters_t fake;

void fake_reset(void);
void fake_emit(music_app_event_t ev, int v);
void fake_set_playing(int index, int pos, int dur);
void fake_set_state(PlayerState s);
void fake_set_device(int mounted, int scanning, int scan_done, int count);
void fake_set_queue_kind(int kind);
void fake_set_device_type(int type);
void fake_set_current_ptr(const MusicInfo *p);
void fake_set_list_items(int use_items);

#endif
