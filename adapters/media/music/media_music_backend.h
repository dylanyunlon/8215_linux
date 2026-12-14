#ifndef MEDIA_MUSIC_BACKEND_H
#define MEDIA_MUSIC_BACKEND_H
#include "media_music.h"

typedef enum {
    MEDIA_MUSIC_COMMAND_PLAY,
    MEDIA_MUSIC_COMMAND_PAUSE,
    MEDIA_MUSIC_COMMAND_NEXT,
    MEDIA_MUSIC_COMMAND_PREVIOUS,
    MEDIA_MUSIC_COMMAND_SEEK,
    MEDIA_MUSIC_COMMAND_PLAY_INDEX,
    MEDIA_MUSIC_COMMAND_MODE,
    MEDIA_MUSIC_COMMAND_SCAN
} media_music_command_t;

int media_music_backend_get_tracks(int first, vs_music_track_t *tracks, int capacity,
                                   uint32_t *revision);
int media_music_backend_play_index(int index, uint32_t revision);
int media_music_backend_play_query(int index, uint32_t revision, vs_music_scope_t scope,
                                   const char *key);
int media_music_backend_init(void);
void media_music_backend_deinit(void);
void media_music_backend_poll(void);
void media_music_backend_enable(bool enabled);
/*
 * SDK 后端将命令复制入有界队列，由唯一工作线程调用播放器。
 * 返回 0 是入队成功；队列满、未启动等失败由实现返回负 errno，结果需从 snapshot 读取。
 */
int media_music_backend_command(media_music_command_t command, int value);
void media_music_backend_snapshot(vs_music_snapshot_t *snapshot);
#endif
