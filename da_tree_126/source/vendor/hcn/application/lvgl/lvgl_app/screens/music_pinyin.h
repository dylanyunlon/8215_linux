#ifndef MUSIC_PINYIN_H
#define MUSIC_PINYIN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint32_t music_pinyin_initial_mask(uint32_t codepoint);

int music_utf8_next(const char *s, uint32_t *cp);

bool music_pinyin_match(const char *text, const char *query);

#ifdef __cplusplus
}
#endif
#endif
