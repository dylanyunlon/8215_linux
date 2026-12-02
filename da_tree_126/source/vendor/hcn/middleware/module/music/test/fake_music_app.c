#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "compat/music_compat.h"
#include "music_app.h"
#include "fake_music_app.h"

#include <stdlib.h>
#include <string.h>

fake_counters_t fake;

static music_app_ui_callback_t g_cb;
static music_app_state_t g_state;
static MusicInfo g_items[4];
static MusicList g_ml;
static storage_device_state_t g_dev;

typedef struct {
    music_app_event_t ev;
    int v;
} posted_t;

static ret_t deliver(const idle_info_t *idle)
{
    posted_t *p = (posted_t *)idle->ctx;
    if (g_cb)
        g_cb(p->ev, &p->v);
    free(p);
    return RET_REMOVE;
}

void fake_emit(music_app_event_t ev, int v)
{
    posted_t *p = (posted_t *)calloc(1, sizeof(*p));
    p->ev = ev;
    p->v = v;
    idle_queue(deliver, p);
}

void fake_reset(void)
{
    memset(&fake, 0, sizeof(fake));
    memset(&g_state, 0, sizeof(g_state));
    memset(g_items, 0, sizeof(g_items));
    memset(&g_ml, 0, sizeof(g_ml));
    memset(&g_dev, 0, sizeof(g_dev));
    g_cb = NULL;
    fake.init_rc = 0;
}

void fake_set_playing(int index, int pos, int dur)
{
    MusicInfo *m = &g_items[0];
    g_state.player_state = PLAYER_STATE_PLAYING;
    g_state.current_position_ms = pos;
    g_state.current_duration_ms = dur;
    g_state.play_mode = PLAY_MODE_REPEAT_ALL;
    g_state.current_device_idx = 0;
    m->uid = 77;
    m->duration_ms = dur;
    m->track_num = 5;
    m->file_size = 4096;
    m->id3_parsed = 1;
    strcpy(m->title, "Title");
    strcpy(m->artist, "Artist");
    strcpy(m->album, "Album");
    strcpy(m->filepath, "/mnt/usb/a/b.mp3");
    strcpy(m->folder_path, "/mnt/usb/a");
    g_state.current_info = m;
    g_ml.items = g_items;
    if (g_ml.count < 4)
        g_ml.count = 4;
    g_dev.music_list = &g_ml;
    fake.cur_idx = index;
}

void fake_set_current_ptr(const MusicInfo *p) { g_state.current_info = p; }
void fake_set_list_items(int use_items) { g_ml.items = use_items ? g_items : NULL; }

void fake_set_state(PlayerState s)
{
    g_state.player_state = s;
}

void fake_set_device(int mounted, int scanning, int scan_done, int count)
{
    g_dev.mounted = mounted;
    g_dev.scanning = scanning;
    g_dev.scan_done = scan_done;
    strcpy(g_dev.mount_point, "/mnt/usb");
    strcpy(g_dev.volume_uuid, "UUID-1");
    g_ml.count = count;
    g_ml.items = g_items;
    g_dev.music_list = &g_ml;
}

void fake_set_queue_kind(int kind) { g_state.playlist_type = (playlist_type_t)kind; }
void fake_set_device_type(int type) { g_dev.type = (storage_type_t)type; }

int music_app_init(music_app_ui_callback_t ui_cb)
{
    fake.init_calls++;
    if (fake.init_rc)
        return fake.init_rc;
    g_cb = ui_cb;
    return 0;
}

void music_app_deinit(void) { fake.deinit_calls++; g_cb = NULL; }
void music_app_save_state(void) { fake.save_calls++; }
void music_app_restore_state(void) { fake.restore_calls++; }
void music_app_on_acc_off(void) { fake.acc_off++; }
void music_app_on_acc_on(void) { fake.acc_on++; }
const music_app_state_t *music_app_get_state(void) { return &g_state; }
int music_app_get_device_count(void) { return fake.dev_count; }
const storage_device_state_t *music_app_get_device(int idx) { return idx == 0 ? &g_dev : NULL; }
void music_app_rescan(void) { fake.rescan_calls++; }
bool music_app_is_player_locked(void) { return fake.locked; }
int music_app_get_current_index(void) { return fake.cur_idx; }
int music_app_get_playlist_count(void) { return fake.playlist_count; }
bool music_app_is_favorite(void) { return fake.is_fav; }

int music_app_safe_play(int index)
{
    if (fake.locked)
        return -1;
    fake.last_play = index;
    fake_set_playing(index, 0, 200000);
    fake_emit(APP_EVENT_STATE_CHANGED, PLAYER_STATE_PLAYING);
    fake_emit(APP_EVENT_TRACK_CHANGED, index);
    fake_emit(APP_EVENT_POSITION_CHANGED, 1000);
    return 0;
}

int music_app_safe_next(void) { if (fake.locked) return -1; fake.next_calls++; return 0; }
int music_app_safe_prev(void) { if (fake.locked) return -1; fake.prev_calls++; return 0; }
void music_app_pause(void) { fake.pause_calls++; }
void music_app_resume(void) { fake.resume_calls++; }
void music_app_stop(void) { fake.stop_calls++; }
void music_app_toggle_play_pause(void) { fake.toggle_calls++; }
void music_app_seek(int position_ms) { fake.last_seek = position_ms; }
void music_app_set_play_mode(PlayMode mode) { fake.last_mode = (int)mode; g_state.play_mode = mode; }

void music_app_get_album_list(const music_group_t **g, int *n) { if (g) *g = NULL; if (n) *n = 0; }
void music_app_get_artist_list(const music_group_t **g, int *n) { if (g) *g = NULL; if (n) *n = 0; }
void music_app_get_folder_list(const char ***f, int *n) { if (f) *f = NULL; if (n) *n = 0; }
const MusicInfo *music_app_get_track_info(int index) { (void)index; return NULL; }
const MusicInfo *music_app_get_favorite_list(int *n) { if (n) *n = 0; return NULL; }
int music_app_search(const char *kw, const MusicInfo **res, int max) { (void)kw; (void)res; (void)max; return 0; }
void music_app_switch_device(int idx) { fake.switch_calls++; fake.last_switch = idx; }
void music_app_seek_forward(int step) { fake.fwd = step; }
void music_app_seek_backward(int step) { fake.bwd = step; }
void music_app_restore_full_playlist(void) { fake.restore_full++; }
void music_app_play_folder(const char *p) { (void)p; }
void music_app_play_group(const music_group_t *g, int index) { (void)g; (void)index; }
const lrc_data_t *music_app_get_lyrics(void) { return NULL; }
int music_app_get_album_art(const uint8_t **d, int *s) { (void)d; (void)s; return -1; }
int music_app_extract_art(const char *p, uint8_t **d, int *s) { (void)p; (void)d; (void)s; fake.extract_calls++; return -1; }
bool favorite_contains(const char *p) { (void)p; return fake.is_fav != 0; }
bool favorite_add(const MusicInfo *m) { (void)m; return false; }
bool favorite_remove(const char *p) { (void)p; return false; }
void favorite_save(void) {}
int hal_music_parse_id3v2(const char *filepath, MusicInfo *info) { (void)filepath; (void)info; return -1; }
int hal_music_available(void) { return 1; }
bool music_app_toggle_favorite(void) { fake.toggle_fav_calls++; fake.is_fav = !fake.is_fav; return fake.is_fav; }
