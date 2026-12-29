#include "video_app.h"

#include <audio/vs_audio.h>
#include <audio/vs_audio_focus.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "app_common.h"
#include "audiofocusmanager.h"
#include "displayfocusmanager.h"
#include "lvgl.h"
#include "media_video.h"
#include "ui_Video.h"
#include "vehicle_services.h"

#define STORAGE_POLL_MS 300
#define STORAGE_MAX 8

static void (*release_other)(void);
static vs_storage_info_t known[STORAGE_MAX];
static int known_count;
static bool primed;

static int audio_acquire(void *user)
{
    audio_focus_request_t request = {VS_AUDIO_FOCUS_LOCAL_MUSIC, FOCUS_MUSIC, FOCUS_GRANTED};
    int rc;
    (void)user;
    rc = audiofocusmanager_request_focus(&request);
    if (rc != 0) return rc;
    rc = vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, true);
    if (rc != 0) {
        audiofocusmanager_release_focus(VS_AUDIO_FOCUS_LOCAL_MUSIC);
        return rc;
    }
    (void)vs_audio_pcm_set_usage(VS_AUDIO_PCM_LOCAL_MUSIC, true);
    return 0;
}

static void audio_release(void *user)
{
    (void)user;
    (void)vs_audio_pcm_set_usage(VS_AUDIO_PCM_LOCAL_MUSIC, false);
    (void)vs_audio_set_output_active(VS_AUDIO_SOURCE_LOCAL_MUSIC, false);
    audiofocusmanager_release_focus(VS_AUDIO_FOCUS_LOCAL_MUSIC);
}

static int is_parked(void *user)
{
    (void)user;
    return vs_signal_get(VS_SIGNAL_PARKING) != 0;
}

static bool is_known(const vs_storage_info_t *list, int count, const char *mount_point)
{
    int i;
    for (i = 0; i < count; i++)
        if (strcmp(list[i].mount_point, mount_point) == 0) return true;
    return false;
}

static void storage_tick(lv_timer_t *timer)
{
    vs_storage_info_t now[STORAGE_MAX];
    int count;
    int i;
    (void)timer;
    count = vs_storage_get_mounts(now, STORAGE_MAX);
    if (count < 0) return;
    if (primed) {
        for (i = 0; i < known_count; i++)
            if (!is_known(now, count, known[i].mount_point))
                media_video_storage_event(false, known[i].mount_point);
        for (i = 0; i < count; i++)
            if (!is_known(known, known_count, now[i].mount_point))
                media_video_storage_event(true, now[i].mount_point);
    }
    memcpy(known, now, sizeof(now[0]) * (size_t)count);
    known_count = count;
    primed = true;
}

void hcn_video_app_storage_event(int event, const char *device, const char *mount_point,
                                 const char *fs_type, int media_type)
{
    (void)device;
    (void)fs_type;
    (void)media_type;
    media_video_storage_event(event == VS_STORAGE_MOUNTED, mount_point);
}

static void on_enter(void)
{
    if (release_other) release_other();
    ui_Video_on_enter();
}

static void on_leave(void)
{
    ui_Video_on_leave();
}

static void on_back(void)
{
    displayfocusmanager_close_current_app();
}

static void autostart_cb(lv_timer_t *timer)
{
    (void)timer;
    displayfocusmanager_open_app(APP_VIDEO);
}

int hcn_video_app_register(void (*release_other_sources)(void))
{
    static const media_video_platform_t platform = {audio_acquire, audio_release, is_parked, NULL, NULL};
    app_desc_t desc;
    release_other = release_other_sources;
    media_video_set_platform(&platform);
    ui_Video_set_back_callback(on_back);
    lv_timer_create(storage_tick, STORAGE_POLL_MS, NULL);
    {
        const char *autostart = getenv("HCN_VIDEO_AUTOSTART");
        if (autostart && autostart[0] == '1') {
            lv_timer_t *t = lv_timer_create(autostart_cb, 5000, NULL);
            lv_timer_set_repeat_count(t, 1);
        }
    }
    memset(&desc, 0, sizeof(desc));
    desc.app_id = APP_VIDEO;
    desc.priority = APP_PRIORITY_MEDIUM;
    desc.name = "video";
    desc.init_cb = ui_Video_screen_init;
    desc.destroy_cb = ui_Video_screen_destroy;
    desc.screen_policy = APP_SCREEN_TRANSIENT;
    desc.on_enter = on_enter;
    desc.on_leave = on_leave;
    desc.statusbar_policy = APP_STATUSBAR_HIDE;
    return displayfocusmanager_register_app(&desc);
}
