#ifndef MUSIC_POST_H
#define MUSIC_POST_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*music_post_fn)(void *ctx);

bool music_post(music_post_fn fn, void *ctx);
int music_post_drain(void);

#ifdef __cplusplus
}
#endif
#endif
