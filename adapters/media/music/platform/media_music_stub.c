#include "media_music_backend.h"
#include <events/vs_events.h>
#include <media/vs_media_backend.h>
#include "media_music_lyrics.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

static vs_music_snapshot_t state;
static bool enabled;
static bool playing_requested;
static uint64_t last_tick;
static vs_music_scope_t playback_scope;
static char playback_key[512];
static bool matches_index(int index)
{
    char key[512];
    if (playback_scope == VS_MUSIC_ALL)
        return true;
    if (playback_scope == VS_MUSIC_ARTIST)
        snprintf(key, sizeof(key), "Media simulator");
    else
        snprintf(key, sizeof(key), "%s %d",
                 playback_scope == VS_MUSIC_ALBUM ? "Album" : "Folder", index / 2 + 1);
    return strcmp(key, playback_key) == 0;
}
static int adjacent_index(int delta, bool ended)
{
    if (ended && state.mode == VS_MUSIC_REPEAT_ONE)
        return state.index;
    int start = state.mode == VS_MUSIC_SHUFFLE ? rand() % state.count : state.index;
    for (int step = 1; step <= state.count; step++) {
        int candidate = start + step * delta;
        if (ended && state.mode == VS_MUSIC_SEQUENCE && candidate >= state.count)
            return -1;
        candidate = (candidate % state.count + state.count) % state.count;
        if (matches_index(candidate))
            return candidate;
    }
    return -1;
}

static uint64_t tick_ms(void)
{
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
#endif
}
static void update_track(void)
{
    snprintf(state.title, sizeof(state.title), "PC music %d", state.index + 1);
    snprintf(state.artist, sizeof(state.artist), "Media simulator");
    const char *directory = getenv("HCN_PC_MUSIC_DIR");
    if (directory != NULL && directory[0])
        snprintf(state.path, sizeof(state.path), "%s/%02d.mp3", directory, state.index + 1);
    else
        snprintf(state.path, sizeof(state.path), "mock://music/%d", state.index + 1);
    state.position_ms = 0;
    state.duration_ms = 180000;
}
int media_music_backend_init(void)
{
    memset(&state, 0, sizeof(state));
    state.ready = true;
    state.catalogue_revision = 1;
    state.count = 3;
    const char *configured_count = getenv("HCN_PC_MUSIC_COUNT");
    if (configured_count != NULL && configured_count[0]) {
        char *end;
        long count = strtol(configured_count, &end, 10);
        if (*end == '\0' && count > 0 && count <= 10000)
            state.count = (int)count;
    }
    playback_scope = VS_MUSIC_ALL;
    playback_key[0] = 0;
    state.index = 0;
    enabled = false;
    playing_requested = false;
    update_track();
    last_tick = tick_ms();
    return 0;
}
void media_music_backend_deinit(void)
{
    media_music_lyrics_clear();
    memset(&state, 0, sizeof(state));
    enabled = false;
}
void media_music_backend_enable(bool active)
{
    enabled = active;
    state.state = enabled && playing_requested ? VS_MUSIC_PLAYING : VS_MUSIC_PAUSED;
    last_tick = tick_ms();
    vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
}
void media_music_backend_poll(void)
{
    uint64_t now = tick_ms();
    if (enabled && state.state == VS_MUSIC_PLAYING) {
        state.position_ms += (int)(now - last_tick);
        if (state.position_ms >= state.duration_ms) {
            int next = adjacent_index(1, true);
            if (next < 0) {
                playing_requested = false;
                state.state = VS_MUSIC_STOPPED;
                state.position_ms = state.duration_ms;
            } else {
                state.index = next;
                update_track();
            }
        }
    }
    last_tick = now;
    media_music_lyrics_update(state.path, state.duration_ms);
    if (enabled && state.state == VS_MUSIC_PLAYING)
        vs_events_schedule(VS_EVENT_MEDIA, 100);
}
int media_music_backend_command(media_music_command_t command, int value)
{
    if (command == MEDIA_MUSIC_COMMAND_MODE) {
        if (value < VS_MUSIC_SEQUENCE || value > VS_MUSIC_SHUFFLE)
            return -EINVAL;
        state.mode = (vs_music_mode_t)value;
        vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
        return 0;
    }
    if (command == MEDIA_MUSIC_COMMAND_PAUSE)
        playing_requested = false;
    else if (command == MEDIA_MUSIC_COMMAND_PLAY)
        playing_requested = true;
    else if (command == MEDIA_MUSIC_COMMAND_NEXT || command == MEDIA_MUSIC_COMMAND_PREVIOUS) {
        int next = adjacent_index(command == MEDIA_MUSIC_COMMAND_NEXT ? 1 : -1, false);
        if (next < 0)
            return -ENOENT;
        state.index = next;
        update_track();
        playing_requested = true;
    } else if (command == MEDIA_MUSIC_COMMAND_SEEK) {
        if (value < 0 || value > state.duration_ms)
            return -EINVAL;
        state.position_ms = value;
    } else if (command == MEDIA_MUSIC_COMMAND_SCAN)
        return 0;
    else
        return -EINVAL;
    state.state = enabled && playing_requested ? VS_MUSIC_PLAYING : VS_MUSIC_PAUSED;
    vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
    return 0;
}
int media_music_backend_get_tracks(int first, vs_music_track_t *tracks, int capacity,
                                   uint32_t *revision)
{
    if (first < 0 || tracks == NULL || capacity <= 0 || revision == NULL)
        return -EINVAL;
    *revision = state.catalogue_revision;
    int count = 0;
    while (first < state.count && count < capacity) {
        tracks[count].index = first;
        tracks[count].duration_ms = 180000;
        snprintf(tracks[count].title, sizeof(tracks[count].title), "PC music %d", first + 1);
        snprintf(tracks[count].artist, sizeof(tracks[count].artist), "Media simulator");
        snprintf(tracks[count].album, sizeof(tracks[count].album), "Album %d", first / 2 + 1);
        snprintf(tracks[count].folder, sizeof(tracks[count].folder), "Folder %d", first / 2 + 1);
        count++;
        first++;
    }
    return count;
}
int media_music_backend_play_index(int index, uint32_t revision)
{
    if (revision != state.catalogue_revision)
        return -EAGAIN;
    if (index < 0 || index >= state.count)
        return -EINVAL;
    playback_scope = VS_MUSIC_ALL;
    playback_key[0] = 0;
    state.index = index;
    update_track();
    playing_requested = true;
    state.state = enabled ? VS_MUSIC_PLAYING : VS_MUSIC_PAUSED;
    vs_media_backend_notify(VS_MEDIA_CHANGED_LOCAL);
    return 0;
}
void media_music_backend_snapshot(vs_music_snapshot_t *snapshot)
{
    *snapshot = state;
}

int media_music_backend_play_query(int index, uint32_t revision, vs_music_scope_t scope,
                                   const char *key)
{
    int result = media_music_backend_play_index(index, revision);
    if (result == 0) {
        playback_scope = scope;
        snprintf(playback_key, sizeof(playback_key), "%s", key);
    }
    return result;
}
