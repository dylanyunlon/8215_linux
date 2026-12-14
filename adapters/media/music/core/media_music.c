#include "media_music.h"
#include "media_music_art.h"
#include "media_music_backend.h"
#include <audio/vs_audio_focus.h>
#include <audio/vs_audio.h>
#include <errno.h>
#include <pthread.h>
#include <string.h>

static pthread_mutex_t focus_mutex = PTHREAD_MUTEX_INITIALIZER;
static bool initialized;
static bool selected;
static bool has_focus;
static int output_error;

/*
 * 焦点通知可能同步进入此函数。先解锁再调用 VS/后端，避免外部回调重入时持有 focus_mutex。
 * selected 是用户选源意图，has_focus 是仲裁结果，两者同时满足才放行音频输出。
 */
static void focus_changed(const audio_focus_change_info_t *info, void *user)
{
    bool enabled;
    int result = 0;
    (void)user;
    if (info == NULL)
        return;
    pthread_mutex_lock(&focus_mutex);
    has_focus = info->state == FOCUS_GRANTED || info->state == FOCUS_GRANTED_TRANSIENT ||
                info->state == FOCUS_GRANTED_TRANSIENT_MAY_DUCK;
    if (info->state == FOCUS_LOST)
        selected = false;
    enabled = initialized && selected && has_focus;
    pthread_mutex_unlock(&focus_mutex);
    if (enabled)
        result = vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, true);
    pthread_mutex_lock(&focus_mutex);
    output_error = result;
    if (result != 0)
        has_focus = false;
    pthread_mutex_unlock(&focus_mutex);
    if (result != 0)
        enabled = false;
    (void)vs_audio_pcm_set_usage(VS_AUDIO_PCM_LOCAL_MUSIC, enabled);
    media_music_backend_enable(enabled);
    if (!enabled)
        (void)vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, false);
}

int media_music_init(void)
{
    int result;
    if (initialized)
        return 0;
    result = vs_audio_init();
    if (result != 0)
        return result;
    result = media_music_backend_init();
    if (result != 0)
        return result;
    pthread_mutex_lock(&focus_mutex);
    selected = false;
    has_focus = false;
    output_error = 0;
    initialized = true;
    pthread_mutex_unlock(&focus_mutex);
    audiofocusmanager_register_focus_callback(VS_AUDIO_FOCUS_LOCAL_MUSIC, focus_changed, NULL);
    return 0;
}

int media_music_select(bool active)
{
    int result;
    audio_focus_request_t request = {VS_AUDIO_FOCUS_LOCAL_MUSIC, FOCUS_MUSIC, FOCUS_GRANTED};
    if (!active && !initialized)
        return 0;
    result = media_music_init();
    if (result != 0)
        return result;
    pthread_mutex_lock(&focus_mutex);
    selected = active;
    pthread_mutex_unlock(&focus_mutex);
    if (!active) {
        media_music_backend_enable(false);
        (void)vs_audio_pcm_set_usage(VS_AUDIO_PCM_LOCAL_MUSIC, false);
        (void)vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, false);
        (void)media_music_backend_command(MEDIA_MUSIC_COMMAND_PAUSE, 0);
        audiofocusmanager_release_focus(VS_AUDIO_FOCUS_LOCAL_MUSIC);
        pthread_mutex_lock(&focus_mutex);
        has_focus = false;
        pthread_mutex_unlock(&focus_mutex);
        return 0;
    }
    pthread_mutex_lock(&focus_mutex);
    output_error = 0;
    pthread_mutex_unlock(&focus_mutex);
    result = audiofocusmanager_request_focus(&request);
    pthread_mutex_lock(&focus_mutex);
    if (result == 0)
        result = output_error;
    pthread_mutex_unlock(&focus_mutex);
    if (result != 0) {
        pthread_mutex_lock(&focus_mutex);
        selected = false;
        has_focus = false;
        pthread_mutex_unlock(&focus_mutex);
        media_music_backend_enable(false);
        (void)vs_audio_pcm_set_usage(VS_AUDIO_PCM_LOCAL_MUSIC, false);
        audiofocusmanager_release_focus(VS_AUDIO_FOCUS_LOCAL_MUSIC);
    }
    return result;
}

static int control(media_music_command_t command, int value)
{
    bool active;
    int result;
    pthread_mutex_lock(&focus_mutex);
    active = initialized && selected && has_focus;
    pthread_mutex_unlock(&focus_mutex);
    if (!active) {
        result = media_music_select(true);
        if (result != 0)
            return result;
        pthread_mutex_lock(&focus_mutex);
        active = has_focus;
        pthread_mutex_unlock(&focus_mutex);
        if (!active)
            return -EAGAIN;
    }
    return media_music_backend_command(command, value);
}

int media_music_play(void)
{
    vs_music_snapshot_t snapshot;
    media_music_get_snapshot(&snapshot);
    if (snapshot.state == VS_MUSIC_PLAYING && snapshot.selected && snapshot.has_focus)
        return 0;
    return control(MEDIA_MUSIC_COMMAND_PLAY, 0);
}

int media_music_play_pause(void)
{
    vs_music_snapshot_t snapshot;
    media_music_get_snapshot(&snapshot);
    if (snapshot.state == VS_MUSIC_PLAYING && snapshot.has_focus)
        return media_music_backend_command(MEDIA_MUSIC_COMMAND_PAUSE, 0);
    return control(MEDIA_MUSIC_COMMAND_PLAY, 0);
}

int media_music_next(void)
{
    return control(MEDIA_MUSIC_COMMAND_NEXT, 0);
}
int media_music_previous(void)
{
    return control(MEDIA_MUSIC_COMMAND_PREVIOUS, 0);
}
int media_music_seek(int position_ms)
{
    vs_music_snapshot_t snapshot;
    if (position_ms < 0)
        return -EINVAL;
    media_music_get_snapshot(&snapshot);
    if (snapshot.duration_ms > 0 && position_ms > snapshot.duration_ms)
        return -EINVAL;
    return control(MEDIA_MUSIC_COMMAND_SEEK, position_ms);
}
int media_music_get_tracks(int first, vs_music_track_t *tracks, int capacity, uint32_t *revision)
{
    if (first < 0 || tracks == NULL || capacity <= 0 || revision == NULL)
        return -EINVAL;
    if (!initialized)
        return -ENODEV;
    return media_music_backend_get_tracks(first, tracks, capacity, revision);
}
int media_music_play_index(int index, uint32_t revision)
{
    if (index < 0)
        return -EINVAL;
    if (!initialized)
        return -ENODEV;
    vs_music_snapshot_t snapshot;
    media_music_get_snapshot(&snapshot);
    if (snapshot.catalogue_revision != revision)
        return -EAGAIN;
    if (index >= snapshot.count)
        return -EINVAL;
    int result = media_music_select(true);
    if (result != 0)
        return result;
    pthread_mutex_lock(&focus_mutex);
    bool active = has_focus;
    pthread_mutex_unlock(&focus_mutex);
    return active ? media_music_backend_play_index(index, revision) : -EAGAIN;
}
int media_music_rescan(void)
{
    int result = media_music_init();
    if (result != 0)
        return result;
    return media_music_backend_command(MEDIA_MUSIC_COMMAND_SCAN, 0);
}
void media_music_poll(void)
{
    if (initialized) {
        vs_music_snapshot_t snapshot;
        media_music_backend_poll();
        media_music_get_snapshot(&snapshot);
        if (snapshot.selected)
            media_music_art_request(snapshot.path);
    }
}
void media_music_get_snapshot(vs_music_snapshot_t *snapshot)
{
    if (snapshot == NULL)
        return;
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->index = -1;
    if (initialized)
        media_music_backend_snapshot(snapshot);
    pthread_mutex_lock(&focus_mutex);
    snapshot->selected = selected;
    snapshot->has_focus = has_focus;
    pthread_mutex_unlock(&focus_mutex);
}
void media_music_deinit(void)
{
    if (!initialized)
        return;
    (void)media_music_select(false);
    audiofocusmanager_unregister_focus_callback(VS_AUDIO_FOCUS_LOCAL_MUSIC);
    media_music_backend_deinit();
    media_music_art_deinit();
    pthread_mutex_lock(&focus_mutex);
    initialized = false;
    selected = false;
    has_focus = false;
    pthread_mutex_unlock(&focus_mutex);
}

int media_music_set_mode(vs_music_mode_t mode)
{
    if (mode < VS_MUSIC_SEQUENCE || mode > VS_MUSIC_SHUFFLE)
        return -EINVAL;
    int result = media_music_init();
    return result == 0 ? media_music_backend_command(MEDIA_MUSIC_COMMAND_MODE, mode) : result;
}
