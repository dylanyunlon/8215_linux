#include "music_player.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define FAKE_DURATION_MS 180000

struct MusicPlayerContext {
    pthread_mutex_t mu;
    TrackRef *refs;
    int count;
    int cur;
    PlayerState state;
    PlayMode mode;
    int pos;
    on_state_changed_fn on_state;
    void *state_ud;
    on_track_changed_fn on_track;
    void *track_ud;
    on_position_changed_fn on_pos;
    void *pos_ud;
};

MusicPlayerContext *music_player_create(void)
{
    MusicPlayerContext *c = (MusicPlayerContext *)calloc(1, sizeof(*c));
    pthread_mutex_init(&c->mu, NULL);
    c->cur = -1;
    c->state = PLAYER_STATE_IDLE;
    return c;
}

void music_player_destroy(MusicPlayerContext *c)
{
    if (!c)
        return;
    free(c->refs);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

int music_player_set_playlist_refs(MusicPlayerContext *c, const TrackRef *refs, int count)
{
    int playing_uid = -1, restored = -1, i;
    TrackRef *copy = NULL;

    if (!c)
        return -1;
    pthread_mutex_lock(&c->mu);
    if (!refs || count <= 0) {
        free(c->refs);
        c->refs = NULL;
        c->count = 0;
        c->cur = -1;
        c->state = PLAYER_STATE_IDLE;
        pthread_mutex_unlock(&c->mu);
        return 0;
    }
    if (c->cur >= 0 && c->cur < c->count)
        playing_uid = c->refs[c->cur].uid;
    copy = (TrackRef *)malloc((size_t)count * sizeof(TrackRef));
    memcpy(copy, refs, (size_t)count * sizeof(TrackRef));
    for (i = 0; playing_uid >= 0 && i < count; i++)
        if (refs[i].uid == playing_uid) {
            restored = i;
            break;
        }
    free(c->refs);
    c->refs = copy;
    c->count = count;
    c->cur = restored;
    pthread_mutex_unlock(&c->mu);
    return 0;
}

int music_player_set_playlist(MusicPlayerContext *c, const MusicList *list)
{
    TrackRef *refs;
    int i, rc;

    if (!c || !list)
        return -1;
    refs = (TrackRef *)calloc((size_t)(list->count > 0 ? list->count : 1), sizeof(TrackRef));
    for (i = 0; i < list->count; i++) {
        refs[i].uid = list->items[i].uid;
        strncpy(refs[i].filepath, list->items[i].filepath, sizeof(refs[i].filepath) - 1);
    }
    rc = music_player_set_playlist_refs(c, refs, list->count);
    free(refs);
    return rc;
}

int music_player_get_playlist_count(MusicPlayerContext *c)
{
    return c ? c->count : 0;
}

const TrackRef *music_player_get_track_ref(MusicPlayerContext *c, int index)
{
    return (c && index >= 0 && index < c->count) ? &c->refs[index] : NULL;
}

const MusicInfo *music_player_get_track_info(MusicPlayerContext *c, int index)
{
    (void)c;
    (void)index;
    return NULL;
}

int music_player_get_current_index(MusicPlayerContext *c)
{
    return c ? c->cur : -1;
}

static void set_state(MusicPlayerContext *c, PlayerState s)
{
    on_state_changed_fn cb;
    void *ud;
    pthread_mutex_lock(&c->mu);
    c->state = s;
    cb = c->on_state;
    ud = c->state_ud;
    pthread_mutex_unlock(&c->mu);
    if (cb)
        cb(s, ud);
}

int music_player_play(MusicPlayerContext *c, int index)
{
    on_track_changed_fn tcb;
    on_position_changed_fn pcb;
    void *tud, *pud;

    if (!c)
        return -1;
    pthread_mutex_lock(&c->mu);
    if (index < 0 || index >= c->count) {
        pthread_mutex_unlock(&c->mu);
        return -1;
    }
    c->cur = index;
    c->pos = 0;
    tcb = c->on_track;
    tud = c->track_ud;
    pcb = c->on_pos;
    pud = c->pos_ud;
    pthread_mutex_unlock(&c->mu);
    if (tcb)
        tcb(index, NULL, tud);
    set_state(c, PLAYER_STATE_PLAYING);
    if (pcb)
        pcb(0, FAKE_DURATION_MS, pud);
    return 0;
}

int music_player_pause(MusicPlayerContext *c)
{
    if (!c || c->state != PLAYER_STATE_PLAYING)
        return -1;
    set_state(c, PLAYER_STATE_PAUSED);
    return 0;
}

int music_player_resume(MusicPlayerContext *c)
{
    if (!c || c->state != PLAYER_STATE_PAUSED)
        return -1;
    set_state(c, PLAYER_STATE_PLAYING);
    return 0;
}

int music_player_stop(MusicPlayerContext *c)
{
    if (!c)
        return -1;
    set_state(c, PLAYER_STATE_STOPPED);
    return 0;
}

static int step(MusicPlayerContext *c, int dir)
{
    int n, next;
    if (!c || c->count <= 0)
        return -1;
    n = c->count;
    if (c->mode == PLAY_MODE_REPEAT_ONE)
        next = c->cur < 0 ? 0 : c->cur;
    else
        next = ((c->cur < 0 ? 0 : c->cur) + dir + n) % n;
    return music_player_play(c, next);
}

int music_player_next(MusicPlayerContext *c) { return step(c, 1); }
int music_player_prev(MusicPlayerContext *c) { return step(c, -1); }

int music_player_seek(MusicPlayerContext *c, int position_ms)
{
    on_position_changed_fn cb;
    void *ud;
    if (!c)
        return -1;
    if (position_ms < 0)
        position_ms = 0;
    if (position_ms > FAKE_DURATION_MS)
        position_ms = FAKE_DURATION_MS;
    pthread_mutex_lock(&c->mu);
    c->pos = position_ms;
    cb = c->on_pos;
    ud = c->pos_ud;
    pthread_mutex_unlock(&c->mu);
    if (cb)
        cb(position_ms, FAKE_DURATION_MS, ud);
    return 0;
}

void music_player_set_mode(MusicPlayerContext *c, PlayMode m)
{
    if (c)
        c->mode = m;
}

PlayMode music_player_get_mode(MusicPlayerContext *c) { return c ? c->mode : PLAY_MODE_SEQUENTIAL; }
PlayerState music_player_get_state(MusicPlayerContext *c) { return c ? c->state : PLAYER_STATE_IDLE; }
int music_player_get_position(MusicPlayerContext *c) { return c ? c->pos : 0; }

void music_player_set_state_callback(MusicPlayerContext *c, on_state_changed_fn cb, void *ud)
{
    if (c) {
        c->on_state = cb;
        c->state_ud = ud;
    }
}

void music_player_set_track_callback(MusicPlayerContext *c, on_track_changed_fn cb, void *ud)
{
    if (c) {
        c->on_track = cb;
        c->track_ud = ud;
    }
}

void music_player_set_position_callback(MusicPlayerContext *c, on_position_changed_fn cb, void *ud)
{
    if (c) {
        c->on_pos = cb;
        c->pos_ud = ud;
    }
}
