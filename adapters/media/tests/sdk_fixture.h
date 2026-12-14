#ifndef MEDIA_MUSIC_SDK_FIXTURE_H
#define MEDIA_MUSIC_SDK_FIXTURE_H
#include <stdio.h>
#include <stdbool.h>
FILE *media_test_fopen(const char *path, const char *mode);
void media_test_mount(bool present);
void media_test_slow_scan(bool slow);
void media_test_available(bool available);
void media_test_finish(void);
int media_test_mode(void);
void media_test_scan_size(int count);
void media_test_hold_scan(bool hold);
void media_test_volume(int volume);
void media_test_cache_reads(bool enabled);
void media_test_cache_cleanup(void);
int media_test_play_count(void);
int media_test_scan_count(void);
FILE *media_test_popen(const char *command, const char *mode);
int media_test_pclose(FILE *stream);
int media_test_rename(const char *source, const char *destination);
#endif
