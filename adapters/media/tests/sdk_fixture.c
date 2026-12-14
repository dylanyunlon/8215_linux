#include "media_music_engine.h"
#include "sdk_fixture.h"
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static bool mounted = true;
static bool slow_scan;
static bool available = true;
static int finish_pending;
static int playback_mode;
static int scan_size = 3;
static int hold_scan;
static int volume_id = 1;
static int play_calls;
static int scan_calls;
static bool cache_reads = true;
static char saved_cache[1024];
void media_test_cache_reads(bool enabled)
{
    cache_reads = enabled;
}
void media_test_cache_cleanup(void)
{
    if (saved_cache[0])
        remove(saved_cache);
}
void media_test_scan_size(int count)
{
    __atomic_store_n(&scan_size, count, __ATOMIC_RELEASE);
}
void media_test_hold_scan(bool hold)
{
    __atomic_store_n(&hold_scan, hold, __ATOMIC_RELEASE);
}
void media_test_volume(int volume)
{
    __atomic_store_n(&volume_id, volume, __ATOMIC_RELEASE);
}
int media_test_play_count(void)
{
    return __atomic_load_n(&play_calls, __ATOMIC_ACQUIRE);
}
int media_test_scan_count(void)
{
    return __atomic_load_n(&scan_calls, __ATOMIC_ACQUIRE);
}
FILE *media_test_popen(const char *command, const char *mode)
{
    (void)command;
    (void)mode;
    FILE *stream = tmpfile();
    if (stream != NULL) {
        fprintf(stream, "/dev/sda1: UUID=%cTEST-%d%c TYPE=%cvfat%c\n", 34,
                __atomic_load_n(&volume_id, __ATOMIC_ACQUIRE), 34, 34, 34);
        rewind(stream);
    }
    return stream;
}
int media_test_pclose(FILE *stream)
{
    return fclose(stream);
}
/* Windows CRT 不覆盖已存在目标；夹具模拟设备 POSIX rename 的替换语义。 */
int media_test_rename(const char *source, const char *destination)
{
#ifdef _WIN32
    remove(destination);
#endif
    return rename(source, destination);
}
void media_test_finish(void)
{
    __atomic_store_n(&finish_pending, 1, __ATOMIC_RELEASE);
}
int media_test_mode(void)
{
    return __atomic_load_n(&playback_mode, __ATOMIC_ACQUIRE);
}
struct MusicPlayerContext {
    on_state_changed_fn state_cb;
    on_track_changed_fn track_cb;
    on_position_changed_fn position_cb;
    void *state_user;
    void *track_user;
    void *position_user;
    int index;
    int count;
    PlayerState state;
};
void media_test_mount(bool present)
{
    pthread_mutex_lock(&mutex);
    mounted = present;
    pthread_mutex_unlock(&mutex);
}
void media_test_slow_scan(bool slow)
{
    pthread_mutex_lock(&mutex);
    slow_scan = slow;
    pthread_mutex_unlock(&mutex);
}
void media_test_available(bool active)
{
    available = active;
}
FILE *media_test_fopen(const char *path, const char *mode)
{
    FILE *result;
    if (strcmp(path, "/proc/mounts") != 0)
        return fopen(path, mode);
    result = tmpfile();
    if (result == NULL)
        return NULL;
    pthread_mutex_lock(&mutex);
    if (mounted)
        fputs("/dev/sda1 /media/ext_sdcard2 vfat rw 0 0\n", result);
    pthread_mutex_unlock(&mutex);
    rewind(result);
    return result;
}
int media_music_engine_available(void)
{
    return available;
}
MusicList *media_music_engine_list_create(int capacity)
{
    (void)capacity;
    return calloc(1, sizeof(MusicList));
}
void media_music_engine_list_destroy(MusicList *list)
{
    free(list->items);
    free(list);
}
int media_music_engine_scan_directory_cancellable(MusicList *list, const char *path,
                                                  const volatile int *generation, int expected,
                                                  scan_progress_fn callback, void *user)
{
    __atomic_add_fetch(&scan_calls, 1, __ATOMIC_RELEASE);
    int total = __atomic_load_n(&scan_size, __ATOMIC_ACQUIRE);
    for (int index = 0; index < total; index++) {
        for (;;) {
            bool slow;
            struct timespec delay = {0, 10000000};
            if (__atomic_load_n(generation, __ATOMIC_ACQUIRE) != expected)
                return -2;
            pthread_mutex_lock(&mutex);
            slow = slow_scan;
            pthread_mutex_unlock(&mutex);
            if (!slow && (index < 8 || !__atomic_load_n(&hold_scan, __ATOMIC_ACQUIRE)))
                break;
            nanosleep(&delay, NULL);
        }
        MusicInfo info = {0};
        info.uid = total - index;
        snprintf(info.title, sizeof(info.title), "SDK track %d", index + 1);
        snprintf(info.artist, sizeof(info.artist), "Fixture artist");
        snprintf(info.filepath, sizeof(info.filepath), "%s/%d.mp3", path, index);
        info.duration_ms = 180000;
        if (media_music_engine_list_append(list, &info) != 0)
            return -ENOMEM;
        if (callback != NULL && list->count % SCAN_PROGRESS_INTERVAL == 0 &&
            callback(list->count, user) != 0)
            return -2;
    }
    return list->count;
}
int media_music_engine_list_append(MusicList *list, const MusicInfo *info)
{
    MusicInfo *items = realloc(list->items, (size_t)(list->count + 1) * sizeof(*items));
    if (items == NULL)
        return -ENOMEM;
    list->items = items;
    list->items[list->count++] = *info;
    return 0;
}
int media_music_engine_scan_set_cache(const char *file)
{
    (void)file;
    return 0;
}
int media_music_engine_db_load(MusicList *list, const char *file)
{
    if (!cache_reads)
        return -1;
    FILE *stream = fopen(file, "rb");
    if (stream == NULL)
        return -1;
    MusicInfo info;
    while (fread(&info, sizeof(info), 1, stream) == 1)
        if (media_music_engine_list_append(list, &info) != 0)
            break;
    fclose(stream);
    return list->count;
}
int media_music_engine_db_save(const MusicList *list, const char *file)
{
    FILE *stream = fopen(file, "wb");
    if (stream == NULL)
        return -1;
    snprintf(saved_cache, sizeof(saved_cache), "%s", file);
    char *temporary = strstr(saved_cache, ".tmp");
    if (temporary != NULL)
        *temporary = '\0';
    size_t count = fwrite(list->items, sizeof(*list->items), (size_t)list->count, stream);
    fclose(stream);
    return count == (size_t)list->count ? 0 : -1;
}

MusicPlayerContext *media_music_engine_player_create(void)
{
    return calloc(1, sizeof(MusicPlayerContext));
}
void media_music_engine_player_destroy(MusicPlayerContext *player)
{
    free(player);
}
void media_music_engine_player_set_state_callback(MusicPlayerContext *player,
                                                  on_state_changed_fn callback, void *user)
{
    player->state_cb = callback;
    player->state_user = user;
}
void media_music_engine_player_set_track_callback(MusicPlayerContext *player,
                                                  on_track_changed_fn callback, void *user)
{
    player->track_cb = callback;
    player->track_user = user;
}
void media_music_engine_player_set_position_callback(MusicPlayerContext *player,
                                                     on_position_changed_fn callback, void *user)
{
    player->position_cb = callback;
    player->position_user = user;
}
void media_music_engine_player_set_mode(MusicPlayerContext *player, PlayMode mode)
{
    (void)player;
    __atomic_store_n(&playback_mode, mode, __ATOMIC_RELEASE);
}
int media_music_engine_player_get_current_index(MusicPlayerContext *player)
{
    if (__atomic_exchange_n(&finish_pending, 0, __ATOMIC_ACQ_REL)) {
        if (media_test_mode() != PLAY_MODE_REPEAT_ONE && player->count > 0)
            player->index = (player->index + 1) % player->count;
        if (player->track_cb != NULL)
            player->track_cb(player->index, NULL, player->track_user);
        if (player->position_cb != NULL)
            player->position_cb(0, 180000, player->position_user);
    }
    return player->index;
}
static int change_state(MusicPlayerContext *player, PlayerState state)
{
    player->state = state;
    if (player->state_cb != NULL)
        player->state_cb(state, player->state_user);
    return 0;
}
PlayerState media_music_engine_player_get_state(MusicPlayerContext *player)
{
    return player->state;
}
int media_music_engine_player_play(MusicPlayerContext *player, int index)
{
    if (player->state == PLAYER_STATE_PAUSED)
        return -EDEADLK;
    __atomic_add_fetch(&play_calls, 1, __ATOMIC_RELEASE);
    player->index = index;
    return change_state(player, PLAYER_STATE_PLAYING);
}
int media_music_engine_player_resume(MusicPlayerContext *player)
{
    return change_state(player, PLAYER_STATE_PLAYING);
}
int media_music_engine_player_pause(MusicPlayerContext *player)
{
    return change_state(player, PLAYER_STATE_PAUSED);
}
int media_music_engine_player_stop(MusicPlayerContext *player)
{
    if (player->state == PLAYER_STATE_PAUSED)
        return -EDEADLK;
    return change_state(player, PLAYER_STATE_STOPPED);
}
int media_music_engine_player_set_playlist_refs(MusicPlayerContext *player, const TrackRef *refs,
                                                int count)
{
    (void)refs;
    player->count = count;
    return 0;
}
int media_music_engine_player_seek(MusicPlayerContext *player, int position)
{
    if (player->position_cb != NULL)
        player->position_cb(position, 180000, player->position_user);
    return 0;
}
