#include "music_viewmodel.h"
#ifdef HCN_APP_HAVE_MUSIC
#include <audio/vs_audio.h>
#include "../model/settings_model.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static music_viewmodel_t state;
static unsigned subscription, settings_subscription;
static bool list_valid;
static music_viewmodel_changed_cb_t notify;
static void *notify_context;
void music_viewmodel_refresh_volume(void)
{
    const settings_model_t *settings = settings_model_get();
    state.volume = settings->volume;
    state.volume_valid = (settings->valid & SETTINGS_MODEL_VOLUME) != 0;
    if (state.volume_valid)
        snprintf(state.volume_text, sizeof(state.volume_text), "%d", state.volume);
    else
        snprintf(state.volume_text, sizeof(state.volume_text), "--");
}

static void format_time(char *text, size_t capacity, int milliseconds)
{
    int seconds = milliseconds > 0 ? milliseconds / 1000 : 0;
    snprintf(text, capacity, "%02d:%02d", seconds / 60, seconds % 60);
}
void music_viewmodel_set_offset(int offset)
{
    offset = offset > 0 ? offset : 0;
    if (list_valid && state.offset == offset &&
        state.revision == media_model_get()->music.catalogue_revision)
        return;
    state.offset = offset;
    uint32_t revision = 0;
    int count = vs_music_get_tracks(state.offset, state.tracks, 6, &revision);
    state.track_count = count >= 0 && revision == media_model_get()->music.catalogue_revision
                            ? count : 0;
    state.revision = revision;
    list_valid = count >= 0 && revision == media_model_get()->music.catalogue_revision;
}
static void update(void)
{
    const vs_music_snapshot_t *snapshot = &media_model_get()->music;
    snprintf(state.title, sizeof(state.title), "%s", snapshot->title);
    snprintf(state.artist, sizeof(state.artist), "%s", snapshot->artist);
    snprintf(state.path, sizeof(state.path), "%s", snapshot->selected ? snapshot->path : "");
    state.position_ms = snapshot->position_ms;
    state.duration_ms = snapshot->duration_ms;
    state.mode = snapshot->mode;
    state.playing = snapshot->state == VS_MUSIC_PLAYING;
    state.scanning = snapshot->scanning;
    state.error = snapshot->state == VS_MUSIC_ERROR;
    state.count = snapshot->count;
    state.selected = snapshot->index;
    format_time(state.position, sizeof(state.position), state.position_ms);
    format_time(state.duration, sizeof(state.duration), state.duration_ms);
    vs_music_lyric_line_t lines[5] = {0};
    state.has_lyrics = vs_music_get_lyrics(snapshot->path, snapshot->position_ms, lines) > 0;
    for (int slot = 0; slot < 5; ++slot)
        snprintf(state.lyrics[slot], sizeof(state.lyrics[slot]), "%s",
                 state.has_lyrics ? lines[slot].text : "");
    music_viewmodel_set_offset(state.offset);
    music_viewmodel_refresh_volume();
}
const char *music_viewmodel_preview(int position_ms)
{
    format_time(state.preview, sizeof(state.preview), position_ms);
    return state.preview;
}
int music_viewmodel_command(const char *command, int value)
{
    if (!command)
        return -EINVAL;
    if (!strcmp(command, "activate"))
        return vs_media_select(VS_MEDIA_LOCAL_MUSIC);
    if (!strcmp(command, "play"))
        return vs_music_play_pause();
    if (!strcmp(command, "previous"))
        return vs_music_previous();
    if (!strcmp(command, "next"))
        return vs_music_next();
    if (!strcmp(command, "mode"))
        return vs_music_set_mode((vs_music_mode_t)((media_model_get()->music.mode + 1) % 4));
    if (!strcmp(command, "select_track")) {
        if (value < 0 || value >= state.track_count)
            return -EINVAL;
        return vs_music_play_index(state.tracks[value].index, state.revision);
    }
    if (!strcmp(command, "seek_commit"))
        return vs_music_seek(value);
    if (!strcmp(command, "seek_back") || !strcmp(command, "seek_forward")) {
        const vs_music_snapshot_t *snapshot = &media_model_get()->music;
        int64_t position = (int64_t)snapshot->position_ms +
                           (!strcmp(command, "seek_forward") ? 5000 : -5000);
        if (position < 0)
            position = 0;
        if (snapshot->duration_ms > 0 && position > snapshot->duration_ms)
            position = snapshot->duration_ms;
        if (position > INT32_MAX)
            position = INT32_MAX;
        return vs_music_seek((int)position);
    }
    if (!strcmp(command, "volume_set")) {
        int result = vs_audio_set_volume(value);
        music_viewmodel_refresh_volume();
        return result;
    }
    return -EINVAL;
}

/** 本地状态变化才重取歌词/目录；封面就绪仅通知 View 按缓存路径重试。 */
static void model_changed(unsigned changes, void *context)
{
    (void)context;
    if (!(changes & (VS_MEDIA_CHANGED_LOCAL | VS_MEDIA_CHANGED_SOURCE |
                     VS_MEDIA_CHANGED_ARTWORK)))
        return;
    if (changes & VS_MEDIA_CHANGED_LOCAL)
        update();
    if (notify)
        notify(notify_context);
}
/** 设置通知更新音量并请求重绘；语言资源仍由 View 翻译。 */
static void settings_changed(unsigned changes, void *context)
{
    (void)changes;
    (void)context;
    music_viewmodel_refresh_volume();
    if (notify)
        notify(notify_context);
}
int music_viewmodel_open(music_viewmodel_changed_cb_t cb, void *context)
{
    if (subscription)
        return -EBUSY;
    if (!cb)
        return -EINVAL;
    int result = media_model_subscribe(model_changed, NULL, &subscription);
    if (result)
        return result;
    result = settings_model_subscribe(settings_changed, NULL, &settings_subscription);
    if (result) {
        (void)media_model_unsubscribe(subscription);
        subscription = 0;
        return result;
    }
    memset(&state, 0, sizeof(state));
    list_valid = false;
    notify = cb;
    notify_context = context;
    update();
    return 0;
}
void music_viewmodel_close(void)
{
    notify = NULL;
    notify_context = NULL;
    if (subscription)
        (void)media_model_unsubscribe(subscription);
    subscription = 0;
    if (settings_subscription)
        (void)settings_model_unsubscribe(settings_subscription);
    settings_subscription = 0;
}
const music_viewmodel_t *music_viewmodel_get(void)
{
    return &state;
}
#endif
