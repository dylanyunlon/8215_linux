#ifndef MUSIC_SEARCH_H
#define MUSIC_SEARCH_H

#include <stdbool.h>
#include <stddef.h>
#include "music_scanner.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MUSIC_SEARCH_MAX 200

int music_search_normalize(const char *in, char *out, size_t out_size);

bool music_search_track_matches(const MusicInfo *mi, const char *raw, const char *query);

int music_search_run(const char *raw, const MusicInfo **out, int max, bool *truncated);

#ifdef __cplusplus
}
#endif
#endif
