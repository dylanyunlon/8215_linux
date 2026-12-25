#ifndef FAKE_VIDEO_APP_H
#define FAKE_VIDEO_APP_H

#include "media_video.h"

typedef struct {
    int poll, sink_calls, select_calls, select_rc, rescans, get_items_calls;
    int play_index_calls, last_play_index, last_play_revision, play_calls, play_pause_calls, pause_calls;
    int next_calls, prev_calls, stop_calls, seek_calls, last_seek, repeat_calls, backend;
    int window[4];
    bool selected;
    char scan_root[256];
} fake_video_counters_t;

fake_video_counters_t *fake_video(void);
void fake_video_reset(void);
void fake_video_set_items(int n, int per_folder);
media_video_snapshot_t *fake_video_snap(void);
void fake_video_push_frame(int w, int h);

#endif
