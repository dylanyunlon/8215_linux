#include "hcn_media_services.h"
#include <media/vs_media_backend.h>
#include <audio/vs_audio.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#ifdef HCN_APP_HAVE_MUSIC
#include "media_music.h"
#include "media_music_art.h"
static const vs_music_backend_t local_backend = {
    .deinit = media_music_deinit,
    .poll = media_music_poll,
    .select = media_music_select,
    .play = media_music_play,
    .play_pause = media_music_play_pause,
    .next = media_music_next,
    .previous = media_music_previous,
    .seek = media_music_seek,
    .rescan = media_music_rescan,
    .set_mode = media_music_set_mode,
    .get_lyrics = media_music_get_lyrics,
    .query_tracks = media_music_query_tracks,
    .get_groups = media_music_get_groups,
    .play_query = media_music_play_query,
    .get_snapshot = media_music_get_snapshot,
};
static const vs_media_art_backend_t art_backend = {
    .request = media_music_art_request,
    .request_data = media_music_art_request_data,
    .pending = media_music_art_pending,
    .acquire = media_music_art_acquire,
    .release = media_music_art_release,
    .cover = media_music_art_cover,
    .background = media_music_art_background,
    .background_tint = media_music_art_background_tint,
};
#endif

#ifdef HCN_APP_HAVE_BT
#include "bt_app.h"
#include "port/bt_focus_adapter.h"

/** 配对、通话与视频焦点桥保持原位；这里只装配媒体会话需要的能力。 */
static int bluetooth_select(bool active)
{
    if (active)
        bt_app_init_async(NULL);
    if (!active)
        bt_app_music_pause();
    bt_app_set_music_audio_enabled(active);
    bt_focus_adapter_set_bluetooth_music_page_selected(active);
    if (active)
        bt_app_music_play();
    return 0;
}
static int bluetooth_play(void)
{
    bt_app_music_play();
    return 0;
}
static int bluetooth_toggle(void)
{
    bt_app_music_play_pause();
    return 0;
}
static int bluetooth_previous(void)
{
    bt_app_music_prev();
    return 0;
}
static int bluetooth_next(void)
{
    bt_app_music_next();
    return 0;
}
static void bluetooth_snapshot(vs_bt_music_snapshot_t *out)
{
    BtAppSnapshot snapshot;
    bt_app_get_snapshot(&snapshot);
    out->connected = snapshot.media_connected;
    out->playing = snapshot.music_playing;
    snprintf(out->title, sizeof(out->title), "%s", snapshot.media_title);
    snprintf(out->artist, sizeof(out->artist), "%s", snapshot.media_artist);
    snprintf(out->album, sizeof(out->album), "%s", snapshot.media_album);
    snprintf(out->position, sizeof(out->position), "%s", snapshot.media_position);
    snprintf(out->duration, sizeof(out->duration), "%s", snapshot.media_duration);
    out->cover_revision = bt_app_media_cover_revision();
}
static const vs_bt_music_backend_t bt_backend = {
    .select = bluetooth_select,
    .play = bluetooth_play,
    .play_pause = bluetooth_toggle,
    .previous = bluetooth_previous,
    .next = bluetooth_next,
    .snapshot = bluetooth_snapshot,
    .cover_copy = bt_app_media_cover_copy,
};
#endif

/** 生命周期随中间件保留，重复选中收音不能重新初始化并打断搜索。 */
static bool radio_initialized;
static int radio_select(bool active)
{
    int result;
    if (active) {
        if (!radio_initialized) {
            result = vs_radio_init(VS_RADIO_AREA_CHINA);
            if (result != 0)
                return result;
            radio_initialized = true;
        }
        result = vs_audio_set_mute(false);
        if (result == 0)
            result = vs_audio_select_source(VS_AUDIO_SOURCE_RADIO);
        if (result == 0)
            result = vs_radio_set_mute(false);
        return result;
    }
    if (!radio_initialized)
        return 0;
    if (vs_radio_is_scanning()) {
        result = vs_radio_scan_stop();
        if (result != 0)
            return result;
    }
    result = vs_audio_select_source(VS_AUDIO_SOURCE_NONE);
    if (result == 0)
        result = vs_radio_set_mute(true);
    return result;
}
static const vs_radio_session_backend_t radio_backend = {
    .select = radio_select,
    .snapshot = vs_radio_get_info,
};

int hcn_media_services_init(void)
{
    return vs_media_register_backends(
#ifdef HCN_APP_HAVE_MUSIC
        &local_backend,
#else
        NULL,
#endif
#ifdef HCN_APP_HAVE_BT
        &bt_backend,
#else
        NULL,
#endif
        &radio_backend,
#ifdef HCN_APP_HAVE_MUSIC
        &art_backend
#else
        NULL
#endif
    );
}
