#ifndef MUSIC_SEARCH_H
#define MUSIC_SEARCH_H

#include <stdbool.h>
#include <stddef.h>
#include "hcn_music_mw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MUSIC_SEARCH_MAX 200

int music_search_normalize(const char *in, char *out, size_t out_size);

bool music_search_track_matches(const hcn_music_mw_track_t *t, const char *raw, const char *query);

typedef bool (*music_search_get_fn)(void *ctx, int index, hcn_music_mw_track_t *out);

int music_search_run_with(int total, music_search_get_fn get, void *ctx, const char *raw, int *out, int max, bool *truncated);

int music_search_run(hcn_music_mw_query_t *all, const char *raw, int *out, int max, bool *truncated);

#ifdef __cplusplus
}
#endif
#endif
