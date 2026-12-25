#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "../media_video_playlist.h"

static unsigned next_rand(mv_playlist_t *pl)
{
    pl->rng = pl->rng * 1103515245u + 12345u;
    return (pl->rng >> 16) & 0x7fff;
}

static void refill_pool(mv_playlist_t *pl)
{
    int i;
    pl->pool_count = 0;
    for (i = 0; i < pl->count; i++)
        if (i != pl->current) pl->pool[pl->pool_count++] = i;
}

static void pool_remove(mv_playlist_t *pl, int index)
{
    int i;
    for (i = 0; i < pl->pool_count; i++) {
        if (pl->pool[i] == index) {
            pl->pool[i] = pl->pool[--pl->pool_count];
            return;
        }
    }
}

static void push_history(mv_playlist_t *pl, int index)
{
    if (index < 0) return;
    if (pl->history_count == MV_HISTORY_MAX) {
        memmove(pl->history, pl->history + 1, sizeof(int) * (MV_HISTORY_MAX - 1));
        pl->history_count--;
    }
    pl->history[pl->history_count++] = index;
}

void mv_playlist_init(mv_playlist_t *pl, unsigned seed)
{
    memset(pl, 0, sizeof(*pl));
    pl->current = -1;
    pl->rng = seed ? seed : 1u;
}

void mv_playlist_free(mv_playlist_t *pl)
{
    free(pl->pool);
    pl->pool = NULL;
    pl->pool_count = 0;
    pl->count = 0;
    pl->current = -1;
    pl->history_count = 0;
}

int mv_playlist_reset(mv_playlist_t *pl, int count, int current)
{
    int *pool;
    if (count < 0) return -EINVAL;
    pool = (int *)realloc(pl->pool, (size_t)(count ? count : 1) * sizeof(int));
    if (!pool) return -ENOMEM;
    pl->pool = pool;
    pl->count = count;
    pl->current = (current >= 0 && current < count) ? current : -1;
    pl->history_count = 0;
    refill_pool(pl);
    return 0;
}

void mv_playlist_set_repeat(mv_playlist_t *pl, media_video_repeat_t repeat)
{
    if (pl->repeat == repeat) return;
    pl->repeat = repeat;
    pl->history_count = 0;
    refill_pool(pl);
}

void mv_playlist_select(mv_playlist_t *pl, int index)
{
    if (index < 0 || index >= pl->count) return;
    if (pl->current != index) push_history(pl, pl->current);
    pl->current = index;
    pool_remove(pl, index);
}

int mv_playlist_next(mv_playlist_t *pl, bool automatic)
{
    int pick;
    if (pl->count <= 0) return -1;
    if (pl->current < 0) {
        pl->current = 0;
        pool_remove(pl, 0);
        return 0;
    }
    if (automatic && pl->repeat == MEDIA_VIDEO_REPEAT_ONE) return pl->current;
    if (pl->count == 1) return pl->current;
    if (pl->repeat == MEDIA_VIDEO_REPEAT_RANDOM) {
        int previous = pl->current;
        bool new_cycle = pl->pool_count == 0;
        if (new_cycle) refill_pool(pl);
        if (pl->pool_count == 0) return pl->current;
        pick = pl->pool[next_rand(pl) % (unsigned)pl->pool_count];
        push_history(pl, previous);
        pl->current = pick;
        pool_remove(pl, pick);
        if (new_cycle) pl->pool[pl->pool_count++] = previous;
        return pick;
    }
    push_history(pl, pl->current);
    pl->current = (pl->current + 1) % pl->count;
    return pl->current;
}

int mv_playlist_prev(mv_playlist_t *pl)
{
    if (pl->count <= 0) return -1;
    if (pl->current < 0) {
        pl->current = pl->count - 1;
        return pl->current;
    }
    if (pl->count == 1) return pl->current;
    if (pl->repeat == MEDIA_VIDEO_REPEAT_RANDOM && pl->history_count > 0) {
        int back = pl->history[--pl->history_count];
        if (back >= 0 && back < pl->count) {
            pl->current = back;
            return back;
        }
    }
    pl->current = (pl->current - 1 + pl->count) % pl->count;
    return pl->current;
}
