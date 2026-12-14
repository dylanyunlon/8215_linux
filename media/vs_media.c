#include "vs_media_backend.h"
#include "../events/vs_events.h"
#include <pthread.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VS_MEDIA_SUBSCRIBERS 8

/** 消费线程独占的服务状态；后端线程只写各 adapter 自己的快照。 */
static vs_music_backend_t music;
static vs_bt_music_backend_t bluetooth;
static vs_radio_session_backend_t radio;
static vs_media_art_backend_t artwork;
static bool registered;
static bool polling;
static vs_media_source_t selected;
static unsigned pending_changes;
static unsigned backend_changes;
static pthread_mutex_t changes_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned next_handle;
static vs_music_snapshot_t previous_music;
static vs_bt_music_snapshot_t previous_bluetooth;
static vs_radio_info_t previous_radio;

/** 单个订阅槽；注销清零，句柄在进程生命周期不复用。 */
typedef struct {
    vs_media_subscription_t handle;
    vs_media_callback_t callback;
    void *context;
} media_subscription_t;
static media_subscription_t subscribers[VS_MEDIA_SUBSCRIBERS];

static void dispatch_event(void *context)
{
    (void)context;
    vs_media_poll();
}

void vs_media_backend_notify(unsigned changes)
{
    pthread_mutex_lock(&changes_lock);
    backend_changes |= changes;
    pthread_mutex_unlock(&changes_lock);
    vs_events_raise(VS_EVENT_MEDIA);
}

int vs_media_register_backends(const vs_music_backend_t *local, const vs_bt_music_backend_t *bt,
                               const vs_radio_session_backend_t *fm,
                               const vs_media_art_backend_t *art)
{
    if (registered)
        return -EBUSY;
    if (local != NULL &&
        (local->deinit == NULL || local->poll == NULL || local->select == NULL ||
         local->play == NULL || local->play_pause == NULL || local->next == NULL ||
         local->previous == NULL || local->seek == NULL || local->rescan == NULL ||
         local->set_mode == NULL || local->get_lyrics == NULL || local->query_tracks == NULL ||
         local->get_groups == NULL || local->play_query == NULL || local->get_snapshot == NULL))
        return -EINVAL;
    if (bt != NULL &&
        (bt->select == NULL || bt->play == NULL || bt->play_pause == NULL || bt->previous == NULL ||
         bt->next == NULL || bt->snapshot == NULL || bt->cover_copy == NULL))
        return -EINVAL;
    if (fm != NULL && (fm->select == NULL || fm->snapshot == NULL))
        return -EINVAL;
    if (art != NULL && (art->request == NULL || art->request_data == NULL || art->pending == NULL ||
                        art->acquire == NULL || art->release == NULL || art->cover == NULL ||
                        art->background == NULL || art->background_tint == NULL))
        return -EINVAL;
    if (local != NULL)
        music = *local;
    if (bt != NULL)
        bluetooth = *bt;
    if (fm != NULL)
        radio = *fm;
    if (art != NULL)
        artwork = *art;
    registered = true;
    previous_music.index = -1;
    vs_events_bind(VS_EVENT_MEDIA, dispatch_event, NULL);
    vs_events_raise(VS_EVENT_MEDIA);
    return 0;
}

bool vs_media_supports(vs_media_source_t source)
{
    switch (source) {
    case VS_MEDIA_NONE:
        return true;
    case VS_MEDIA_LOCAL_MUSIC:
        return music.select != NULL;
    case VS_MEDIA_RADIO:
        return radio.select != NULL;
    case VS_MEDIA_BLUETOOTH:
        return bluetooth.select != NULL;
    default:
        return false;
    }
}

/** 先停用旧源；错误保留逻辑选择，调用方可重试，避免同时放行两个输出。 */
static int select_backend(vs_media_source_t source, bool active, bool autoplay)
{
    switch (source) {
    case VS_MEDIA_LOCAL_MUSIC: {
        int result = music.select(active);
        if (result == 0 && active && autoplay)
            result = music.play();
        if (result != 0 && active)
            (void)music.select(false);
        return result;
    }
    case VS_MEDIA_RADIO:
        return radio.select(active);
    case VS_MEDIA_BLUETOOTH:
        return bluetooth.select(active);
    default:
        return 0;
    }
}

static bool audio_pending;
static vs_media_source_t startup_source;

static int select_source(vs_media_source_t source, bool autoplay)
{
    if (source < VS_MEDIA_NONE || source >= VS_MEDIA_SOURCE_COUNT)
        return -EINVAL;
    if (!vs_media_supports(source))
        return -ENODEV;
    if (audio_pending) {
        if (!autoplay)
            return -EAGAIN;
        startup_source = source;
        return 0;
    }
    int result = 0;
    if (selected != source) {
        result = select_backend(selected, false, false);
        if (result != 0)
            return result;
        selected = VS_MEDIA_NONE;
        pending_changes |= VS_MEDIA_CHANGED_SOURCE;
        vs_events_raise(VS_EVENT_MEDIA);
    }
    result = select_backend(source, true, autoplay);
    if (result == 0) {
        if (selected != source)
            pending_changes |= VS_MEDIA_CHANGED_SOURCE;
        selected = source;
    } else {
        (void)select_backend(source, false, false);
        selected = VS_MEDIA_NONE;
        pending_changes |= VS_MEDIA_CHANGED_SOURCE;
    }
    vs_events_raise(VS_EVENT_MEDIA);
    return result;
}

int vs_media_select(vs_media_source_t source)
{
    return select_source(source, true);
}

int vs_media_set_audio_pending(bool pending)
{
    if (audio_pending == pending)
        return 0;
    audio_pending = pending;
    const vs_media_source_t source = startup_source;
    startup_source = VS_MEDIA_NONE;
    return pending || source == VS_MEDIA_NONE ? 0 : vs_media_select(source);
}

vs_media_source_t vs_media_selected(void)
{
    return selected;
}

void vs_music_get_snapshot(vs_music_snapshot_t *snapshot)
{
    if (snapshot == NULL)
        return;
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->index = -1;
    if (music.get_snapshot != NULL)
        music.get_snapshot(snapshot);
}

void vs_bt_music_get_snapshot(vs_bt_music_snapshot_t *snapshot)
{
    if (snapshot == NULL)
        return;
    memset(snapshot, 0, sizeof(*snapshot));
    if (bluetooth.snapshot != NULL)
        bluetooth.snapshot(snapshot);
    if (!snapshot->connected) {
        snapshot->playing = false;
        snapshot->title[0] = snapshot->artist[0] = snapshot->album[0] = '\0';
        snapshot->position[0] = snapshot->duration[0] = '\0';
    }
}

int vs_media_subscribe(vs_media_callback_t callback, void *context, vs_media_subscription_t *handle)
{
    if (callback == NULL || handle == NULL)
        return -EINVAL;
    if (next_handle == UINT_MAX)
        return -EOVERFLOW;
    for (unsigned index = 0; index < VS_MEDIA_SUBSCRIBERS; index++) {
        if (subscribers[index].handle == 0) {
            subscribers[index].handle = ++next_handle;
            subscribers[index].callback = callback;
            subscribers[index].context = context;
            *handle = subscribers[index].handle;
            return 0;
        }
    }
    return -ENOSPC;
}

int vs_media_unsubscribe(vs_media_subscription_t handle)
{
    if (handle == 0)
        return -EINVAL;
    for (unsigned index = 0; index < VS_MEDIA_SUBSCRIBERS; index++) {
        if (subscribers[index].handle == handle) {
            memset(&subscribers[index], 0, sizeof(subscribers[index]));
            return 0;
        }
    }
    return -ENOENT;
}

void vs_media_poll(void)
{
    if (polling || !registered)
        return;
    polling = true;
    pthread_mutex_lock(&changes_lock);
    unsigned hints = backend_changes;
    backend_changes = 0;
    pthread_mutex_unlock(&changes_lock);
    /* 目录、歌词、预置表和封面变化不一定改变主快照，必须保留来源脏位。 */
    pending_changes |= hints & (VS_MEDIA_CHANGED_LOCAL | VS_MEDIA_CHANGED_BLUETOOTH |
                                VS_MEDIA_CHANGED_RADIO | VS_MEDIA_CHANGED_ARTWORK);
    if (music.poll != NULL)
        music.poll();
    vs_music_snapshot_t local;
    vs_bt_music_snapshot_t bt;
    vs_radio_info_t fm = {0};
    vs_music_get_snapshot(&local);
    vs_bt_music_get_snapshot(&bt);
    if (radio.snapshot != NULL && selected == VS_MEDIA_RADIO)
        radio.snapshot(&fm);
    if (memcmp(&local, &previous_music, sizeof(local)) != 0)
        pending_changes |= VS_MEDIA_CHANGED_LOCAL;
    if (memcmp(&bt, &previous_bluetooth, sizeof(bt)) != 0)
        pending_changes |= VS_MEDIA_CHANGED_BLUETOOTH;
    if (memcmp(&fm, &previous_radio, sizeof(fm)) != 0)
        pending_changes |= VS_MEDIA_CHANGED_RADIO;
    /* 媒体通道晚于电话通道连接时，在服务层恢复已选蓝牙源。 */
    if (selected == VS_MEDIA_BLUETOOTH && bt.connected && !previous_bluetooth.connected)
        (void)bluetooth.select(true);
    previous_music = local;
    previous_bluetooth = bt;
    previous_radio = fm;
    unsigned changes = pending_changes;
    pending_changes = 0;
    vs_media_subscription_t handles[VS_MEDIA_SUBSCRIBERS];
    for (unsigned index = 0; index < VS_MEDIA_SUBSCRIBERS; index++)
        handles[index] = subscribers[index].handle;
    for (unsigned index = 0; changes != 0 && index < VS_MEDIA_SUBSCRIBERS; index++) {
        if (handles[index] != 0 && subscribers[index].handle == handles[index])
            subscribers[index].callback(changes, subscribers[index].context);
    }
    polling = false;
}

void vs_media_deinit(void)
{
    if (polling)
        return;
    vs_events_bind(VS_EVENT_MEDIA, NULL, NULL);
    (void)vs_media_select(VS_MEDIA_NONE);
    if (music.deinit != NULL)
        music.deinit();
    memset(&music, 0, sizeof(music));
    memset(&bluetooth, 0, sizeof(bluetooth));
    memset(&radio, 0, sizeof(radio));
    memset(&artwork, 0, sizeof(artwork));
    memset(subscribers, 0, sizeof(subscribers));
    memset(&previous_music, 0, sizeof(previous_music));
    memset(&previous_bluetooth, 0, sizeof(previous_bluetooth));
    memset(&previous_radio, 0, sizeof(previous_radio));
    selected = VS_MEDIA_NONE;
    audio_pending = false;
    startup_source = VS_MEDIA_NONE;
    pending_changes = 0;
    registered = false;
    pthread_mutex_lock(&changes_lock);
    backend_changes = 0;
    pthread_mutex_unlock(&changes_lock);
    vs_events_bind(VS_EVENT_MEDIA, NULL, NULL);
}

/** 本地音乐控制先建立独占媒体会话，避免全屏页面绕过跨源停播。 */
static int local_session(void)
{
    if (music.select == NULL)
        return -ENODEV;
    return selected == VS_MEDIA_LOCAL_MUSIC ? 0 : select_source(VS_MEDIA_LOCAL_MUSIC, false);
}

int vs_music_play(void)
{
    if (audio_pending)
        return vs_media_select(VS_MEDIA_LOCAL_MUSIC);
    int result = local_session();
    return result == 0 ? music.play() : result;
}

int vs_music_play_pause(void)
{
    if (selected != VS_MEDIA_LOCAL_MUSIC)
        return vs_media_select(VS_MEDIA_LOCAL_MUSIC);
    return music.play_pause();
}

int vs_music_next(void)
{
    int result = local_session();
    return result == 0 ? music.next() : result;
}

int vs_music_previous(void)
{
    int result = local_session();
    return result == 0 ? music.previous() : result;
}

int vs_music_seek(int position_ms)
{
    if (position_ms < 0)
        return -EINVAL;
    vs_music_snapshot_t snapshot;
    vs_music_get_snapshot(&snapshot);
    if (snapshot.duration_ms > 0 && position_ms > snapshot.duration_ms)
        return -EINVAL;
    int result = local_session();
    return result == 0 ? music.seek(position_ms) : result;
}
int vs_music_rescan(void)
{
    return music.rescan != NULL ? music.rescan() : -ENODEV;
}
int vs_music_set_mode(vs_music_mode_t mode)
{
    if (mode < VS_MUSIC_SEQUENCE || mode > VS_MUSIC_SHUFFLE)
        return -EINVAL;
    return music.set_mode != NULL ? music.set_mode(mode) : -ENODEV;
}
int vs_music_get_lyrics(const char *path, int position_ms, vs_music_lyric_line_t lines[5])
{
    if (path == NULL || lines == NULL || position_ms < 0)
        return -EINVAL;
    return music.get_lyrics != NULL ? music.get_lyrics(path, position_ms, lines) : -ENODEV;
}
int vs_music_query_tracks(vs_music_scope_t scope, const char *key, int first,
                          vs_music_track_t *tracks, int capacity, uint32_t *revision)
{
    if (scope < VS_MUSIC_ALL || scope > VS_MUSIC_ARTIST || key == NULL || first < 0 ||
        tracks == NULL || capacity <= 0 || revision == NULL)
        return -EINVAL;
    return music.query_tracks != NULL
               ? music.query_tracks(scope, key, first, tracks, capacity, revision)
               : -ENODEV;
}
int vs_music_get_groups(vs_music_scope_t scope, int first, char (*keys)[512], int capacity,
                        uint32_t *revision)
{
    if (scope < VS_MUSIC_FOLDER || scope > VS_MUSIC_ARTIST || first < 0 || keys == NULL ||
        capacity <= 0 || revision == NULL)
        return -EINVAL;
    return music.get_groups != NULL ? music.get_groups(scope, first, keys, capacity, revision)
                                    : -ENODEV;
}
int vs_music_get_tracks(int first, vs_music_track_t *tracks, int capacity, uint32_t *revision)
{
    return vs_music_query_tracks(VS_MUSIC_ALL, "", first, tracks, capacity, revision);
}
int vs_music_play_query(vs_music_scope_t scope, const char *key, int index, uint32_t revision)
{
    if (scope < VS_MUSIC_ALL || scope > VS_MUSIC_ARTIST || key == NULL || index < 0)
        return -EINVAL;
    /* 目录校验交给后端；过期请求不能先切源或触发第一首播放。 */
    if (music.play_query == NULL)
        return -ENODEV;
    vs_music_snapshot_t snapshot;
    vs_music_get_snapshot(&snapshot);
    if (snapshot.catalogue_revision != revision)
        return -EAGAIN;
    vs_music_track_t track;
    uint32_t current_revision;
    int count = music.query_tracks(scope, key, index, &track, 1, &current_revision);
    if (count < 0)
        return count;
    if (current_revision != revision)
        return -EAGAIN;
    if (count == 0)
        return -ENOENT;
    int result = local_session();
    return result == 0 ? music.play_query(scope, key, index, revision) : result;
}
int vs_music_play_index(int index, uint32_t revision)
{
    return vs_music_play_query(VS_MUSIC_ALL, "", index, revision);
}

int vs_bt_music_play(void)
{
    if (bluetooth.play == NULL)
        return -ENODEV;
    vs_bt_music_snapshot_t snapshot;
    vs_bt_music_get_snapshot(&snapshot);
    if (!snapshot.connected)
        return -ENOTCONN;
    if (audio_pending)
        return vs_media_select(VS_MEDIA_BLUETOOTH);
    int result = selected == VS_MEDIA_BLUETOOTH ? 0 : vs_media_select(VS_MEDIA_BLUETOOTH);
    return result == 0 ? bluetooth.play() : result;
}

int vs_bt_music_play_pause(void)
{
    if (bluetooth.play_pause == NULL)
        return -ENODEV;
    vs_bt_music_snapshot_t snapshot;
    vs_bt_music_get_snapshot(&snapshot);
    if (!snapshot.connected)
        return -ENOTCONN;
    if (selected != VS_MEDIA_BLUETOOTH)
        return vs_media_select(VS_MEDIA_BLUETOOTH);
    return bluetooth.play_pause();
}

int vs_bt_music_previous(void)
{
    if (audio_pending)
        return -EAGAIN;
    if (bluetooth.previous == NULL)
        return -ENODEV;
    vs_bt_music_snapshot_t snapshot;
    vs_bt_music_get_snapshot(&snapshot);
    if (!snapshot.connected)
        return -ENOTCONN;
    int result = selected == VS_MEDIA_BLUETOOTH ? 0 : vs_media_select(VS_MEDIA_BLUETOOTH);
    return result == 0 ? bluetooth.previous() : result;
}

int vs_bt_music_next(void)
{
    if (audio_pending)
        return -EAGAIN;
    if (bluetooth.next == NULL)
        return -ENODEV;
    vs_bt_music_snapshot_t snapshot;
    vs_bt_music_get_snapshot(&snapshot);
    if (!snapshot.connected)
        return -ENOTCONN;
    int result = selected == VS_MEDIA_BLUETOOTH ? 0 : vs_media_select(VS_MEDIA_BLUETOOTH);
    return result == 0 ? bluetooth.next() : result;
}

void vs_media_art_request(const char *path)
{
    if (artwork.request != NULL && path != NULL)
        artwork.request(path);
}
int vs_media_art_request_data(const char *key, const uint8_t *data, size_t size)
{
    if (key == NULL || (data == NULL && size != 0))
        return -EINVAL;
    return artwork.request_data != NULL ? artwork.request_data(key, data, size) : -ENODEV;
}
bool vs_media_art_pending(const char *path)
{
    return path != NULL && artwork.pending != NULL && artwork.pending(path);
}
vs_media_art_t *vs_media_art_acquire(const char *path)
{
    return path != NULL && artwork.acquire != NULL ? artwork.acquire(path) : NULL;
}
void vs_media_art_release(vs_media_art_t *art)
{
    if (art != NULL && artwork.release != NULL)
        artwork.release(art);
}
vs_media_art_pixels_t vs_media_art_cover(const vs_media_art_t *art)
{
    vs_media_art_pixels_t empty = {0};
    return art != NULL && artwork.cover != NULL ? artwork.cover(art) : empty;
}
vs_media_art_pixels_t vs_media_art_background(const vs_media_art_t *art)
{
    vs_media_art_pixels_t empty = {0};
    return art != NULL && artwork.background != NULL ? artwork.background(art) : empty;
}
uint8_t vs_media_art_background_tint(const vs_media_art_t *art, bool day)
{
    return art != NULL && artwork.background_tint != NULL ? artwork.background_tint(art, day) : 0;
}

int vs_bt_music_art_request(unsigned revision)
{
    if (bluetooth.cover_copy == NULL || artwork.request_data == NULL)
        return -ENODEV;
    vs_bt_music_snapshot_t snapshot;
    vs_bt_music_get_snapshot(&snapshot);
    if (!snapshot.connected)
        return -ENOTCONN;
    if (snapshot.cover_revision != revision)
        return -EAGAIN;
    char key[64];
    snprintf(key, sizeof(key), "bt-cover:%u", revision);
    int result = artwork.request_data(key, NULL, 0);
    if (result != 0) {
        unsigned char *data = NULL;
        size_t size = bluetooth.cover_copy(revision, &data);
        result = artwork.request_data(key, data, size);
        free(data);
    }
    return result;
}
