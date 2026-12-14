#include "bt_music_viewmodel.h"
#ifdef HCN_APP_HAVE_BT
#include <audio/vs_audio.h>
#include "../model/settings_model.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>
static bt_music_viewmodel_t state;
static unsigned subscription, settings_subscription;
static bt_music_viewmodel_changed_cb_t notify;
static void *notify_context;
void bt_music_viewmodel_refresh_volume(void)
{
    const settings_model_t *settings = settings_model_get();
    state.volume = settings->volume;
    state.volume_valid = (settings->valid & SETTINGS_MODEL_VOLUME) != 0;
    if (state.volume_valid)
        snprintf(state.volume_text, sizeof(state.volume_text), "%d", state.volume);
    else
        snprintf(state.volume_text, sizeof(state.volume_text), "--");
}

static int time_seconds(const char *value)
{
    unsigned minutes, seconds;
    if (sscanf(value, "%u:%u", &minutes, &seconds) != 2 || seconds >= 60 ||
        minutes > (unsigned)(INT_MAX / 60 - 1))
        return 0;
    return (int)(minutes * 60 + seconds);
}
static void update(void)
{
    const vs_bt_music_snapshot_t *snapshot = &media_model_get()->bluetooth;
    state.connected = snapshot->connected;
    state.cover_revision = snapshot->cover_revision;
    state.playing = snapshot->playing;
    snprintf(state.title, sizeof(state.title), "%s", state.connected ? snapshot->title : "");
    snprintf(state.album, sizeof(state.album), "%s", state.connected ? snapshot->album : "");
    snprintf(state.artist, sizeof(state.artist), "%s", state.connected ? snapshot->artist : "");
    snprintf(state.position, sizeof(state.position), "%s",
             state.connected && snapshot->position[0] ? snapshot->position : "00:00");
    snprintf(state.duration, sizeof(state.duration), "%s",
             state.connected && snapshot->duration[0] ? snapshot->duration : "00:00");
    state.position_seconds = time_seconds(state.position);
    state.duration_seconds = time_seconds(state.duration);
    bt_music_viewmodel_refresh_volume();
}
int bt_music_viewmodel_command(const char *command, int value)
{
    if (!command)
        return -EINVAL;
    if (!strcmp(command, "activate"))
        return vs_media_select(VS_MEDIA_BLUETOOTH);
    if (!strcmp(command, "play"))
        return vs_bt_music_play_pause();
    if (!strcmp(command, "previous"))
        return vs_bt_music_previous();
    if (!strcmp(command, "next"))
        return vs_bt_music_next();
    if (!strcmp(command, "volume_set")) {
        int result = vs_audio_set_volume(value);
        bt_music_viewmodel_refresh_volume();
        return result;
    }
    return -EINVAL;
}

/** ARTWORK 单独到达也必须传递最新封面版本；不响应其他媒体源的状态通知。 */
static void model_changed(unsigned changes, void *context)
{
    (void)context;
    if (!(changes & (VS_MEDIA_CHANGED_BLUETOOTH | VS_MEDIA_CHANGED_SOURCE |
                     VS_MEDIA_CHANGED_ARTWORK)))
        return;
    if (changes & (VS_MEDIA_CHANGED_BLUETOOTH | VS_MEDIA_CHANGED_ARTWORK))
        update();
    if (notify)
        notify(notify_context);
}
/** 设置通知更新音量并请求重绘；语言资源仍由 View 翻译。 */
static void settings_changed(unsigned changes, void *context)
{
    (void)changes;
    (void)context;
    bt_music_viewmodel_refresh_volume();
    if (notify)
        notify(notify_context);
}
int bt_music_viewmodel_open(bt_music_viewmodel_changed_cb_t cb, void *context)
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
    notify = cb;
    notify_context = context;
    update();
    return 0;
}
void bt_music_viewmodel_close(void)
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
const bt_music_viewmodel_t *bt_music_viewmodel_get(void)
{
    return &state;
}
#endif
