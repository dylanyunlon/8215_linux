#include "media_music.h"
#include "media_music_backend.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static const char *group_key(const vs_music_track_t *track, vs_music_scope_t scope)
{
    if (scope == VS_MUSIC_FOLDER)
        return track->folder;
    if (scope == VS_MUSIC_ALBUM)
        return track->album;
    if (scope == VS_MUSIC_ARTIST)
        return track->artist;
    return "";
}
int media_music_query_tracks(vs_music_scope_t scope, const char *key, int first,
                             vs_music_track_t *tracks, int capacity, uint32_t *revision)
{
    if (scope < VS_MUSIC_ALL || scope > VS_MUSIC_ARTIST || key == NULL || first < 0 ||
        tracks == NULL || capacity <= 0 || revision == NULL)
        return -EINVAL;
    vs_music_snapshot_t snapshot;
    media_music_get_snapshot(&snapshot);
    *revision = snapshot.catalogue_revision;
    int matches = 0, copied = 0;
    for (int offset = 0; offset < snapshot.count;) {
        vs_music_track_t window[8];
        uint32_t version;
        int count = media_music_get_tracks(offset, window, 8, &version);
        if (count < 0)
            return count;
        if (version != *revision)
            return -EAGAIN;
        if (count == 0)
            break;
        for (int slot = 0; slot < count; slot++) {
            if (scope != VS_MUSIC_ALL && strcmp(group_key(&window[slot], scope), key) != 0)
                continue;
            if (matches++ >= first && copied < capacity)
                tracks[copied++] = window[slot];
        }
        if (copied == capacity)
            break;
        offset += count;
    }
    return copied;
}
int media_music_get_groups(vs_music_scope_t scope, int first, char (*keys)[512], int capacity,
                           uint32_t *revision)
{
    if (scope < VS_MUSIC_FOLDER || scope > VS_MUSIC_ARTIST || first < 0 || keys == NULL ||
        capacity <= 0 || revision == NULL)
        return -EINVAL;
    vs_music_snapshot_t snapshot;
    media_music_get_snapshot(&snapshot);
    *revision = snapshot.catalogue_revision;
    char (*unique)[512] = NULL;
    int allocated = 0, total = 0, result = 0;
    for (int offset = 0; offset < snapshot.count;) {
        vs_music_track_t window[8];
        uint32_t version;
        int count = media_music_get_tracks(offset, window, 8, &version);
        if (count < 0 || version != *revision) {
            result = count < 0 ? count : -EAGAIN;
            break;
        }
        if (count == 0)
            break;
        for (int slot = 0; slot < count; slot++) {
            const char *value = group_key(&window[slot], scope);
            int group;
            for (group = 0; group < total; group++)
                if (strcmp(unique[group], value) == 0)
                    break;
            if (group != total)
                continue;
            if (total == allocated) {
                int next = allocated == 0 ? 16 : allocated * 2;
                if (next < allocated || next > 100000) {
                    result = -EOVERFLOW;
                    break;
                }
                void *grown = realloc(unique, (size_t)next * sizeof(*unique));
                if (grown == NULL) {
                    result = -ENOMEM;
                    break;
                }
                unique = grown;
                allocated = next;
            }
            strncpy(unique[total], value, 511);
            unique[total++][511] = '\0';
        }
        if (result != 0)
            break;
        offset += count;
    }
    if (result == 0) {
        for (int index = first; index < total && result < capacity; index++)
            memcpy(keys[result++], unique[index], 512);
    }
    free(unique);
    return result;
}
int media_music_play_query(vs_music_scope_t scope, const char *key, int index, uint32_t revision)
{
    if (index < 0 || key == NULL || strlen(key) >= 512)
        return -EINVAL;
    vs_music_track_t track;
    uint32_t version;
    int count = media_music_query_tracks(scope, key, index, &track, 1, &version);
    if (count < 0)
        return count;
    if (version != revision)
        return -EAGAIN;
    if (count == 0)
        return -ENOENT;
    int result = media_music_select(true);
    return result == 0 ? media_music_backend_play_query(track.index, revision, scope, key) : result;
}
