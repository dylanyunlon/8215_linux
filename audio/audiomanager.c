/**
 * @file audiomanager.c
 * @brief 媒体输出路由与收音焦点协调；各源 SDK 的启停由 adapter 负责。
 */

#include "vs_audio.h"
#include "vs_audio_focus.h"
#include "../settings/vs_settings.h"
#include <mw/hal_audio.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

/* ADEC 策略增益集中于此；本地音乐 PCM 衰减在 pcm_policy.c 配置。
 * 本模块无状态锁，调用方须串行执行音源控制与相关焦点操作。 */
#define RADIO_DECODER_GAIN 0x20000u
#define BLUETOOTH_MUSIC_DECODER_GAIN 0x20000u
static bool initialized;
static bool source_focus_owned;
static vs_audio_source_t selected_source;
static bool source_muted[VS_AUDIO_SOURCE_BLUETOOTH_MUSIC + 1];
static vs_audio_status_t state;

static bool is_digital_source(vs_audio_source_t source)
{
    return source == VS_AUDIO_SOURCE_LOCAL_MUSIC || source == VS_AUDIO_SOURCE_BLUETOOTH_MUSIC;
}

/* 先关闭当前路由，再恢复收音/蓝牙的 ADEC 增益；失败保留活动源供状态查询。 */
static int stop_route(void)
{
    int result = 0;
    if (state.active_source == VS_AUDIO_SOURCE_RADIO)
        result = hal_audio_linein_stop();
    else if (is_digital_source(state.active_source))
        result = hal_audio_output_stop();
    if (result == 0 && (state.active_source == VS_AUDIO_SOURCE_BLUETOOTH_MUSIC ||
                        state.active_source == VS_AUDIO_SOURCE_RADIO))
        result = hal_audio_reset_decoder_gain();
    if (result == 0)
        state.active_source = VS_AUDIO_SOURCE_NONE;
    state.last_error = result;
    return result;
}

/* 按请求源应用独立静音和增益；失败清理已打开的路由，并记录原始错误。 */
static int start_route(void)
{
    int result;
    if (state.requested_source == VS_AUDIO_SOURCE_RADIO) {
        state.muted = source_muted[state.requested_source];
        result = hal_audio_linein_start();
        if (result == 0)
            result = hal_audio_set_decoder_gain(RADIO_DECODER_GAIN);
        if (result == 0)
            result = hal_audio_linein_set_mute(state.muted);
    } else if (is_digital_source(state.requested_source)) {
        state.muted = source_muted[state.requested_source];
        result = state.requested_source == VS_AUDIO_SOURCE_BLUETOOTH_MUSIC
                     ? hal_audio_set_decoder_gain(BLUETOOTH_MUSIC_DECODER_GAIN)
                     : 0;
        if (result == 0)
            result = state.muted ? hal_audio_output_stop() : hal_audio_output_start();
    } else {
        return -EINVAL;
    }
    if (result != 0) {
        if (state.requested_source == VS_AUDIO_SOURCE_BLUETOOTH_MUSIC ||
            state.requested_source == VS_AUDIO_SOURCE_RADIO) {
            int reset = hal_audio_reset_decoder_gain();
            if (reset != 0)
                fprintf(stderr, "[vs_audio] gain reset failed: %d\n", reset);
        }
        int cleanup = state.requested_source == VS_AUDIO_SOURCE_RADIO ? hal_audio_linein_stop()
                                                                      : hal_audio_output_stop();
        if (cleanup != 0)
            fprintf(stderr, "[vs_audio] cleanup failed: %d\n", cleanup);
        state.active_source = cleanup == 0 ? VS_AUDIO_SOURCE_NONE : state.requested_source;
    } else {
        state.active_source = state.requested_source;
    }
    state.last_error = result;
    return result;
}

/* 焦点通知同步到达；临时失焦保留 selected_source，永久失焦才清除选择。 */
static void focus_changed(const audio_focus_change_info_t *info, void *user_data)
{
    (void)user_data;
    if (info == NULL || !initialized)
        return;
    state.has_focus = info->state == FOCUS_GRANTED || info->state == FOCUS_GRANTED_TRANSIENT ||
                      info->state == FOCUS_GRANTED_TRANSIENT_MAY_DUCK;
    source_focus_owned = state.has_focus;
    if (state.has_focus) {
        state.requested_source = selected_source;
        start_route();
    } else {
        stop_route();
        if (info->state == FOCUS_LOST) {
            selected_source = VS_AUDIO_SOURCE_NONE;
            state.requested_source = VS_AUDIO_SOURCE_NONE;
        }
    }
    fprintf(stderr, "[vs_audio] focus=%d active=%d mute=%d error=%d\n", state.has_focus,
            state.active_source, state.muted, state.last_error);
}

/** 后端来源线程只提交事件，不在音量锁内读取硬件或调用应用。 */
static void volume_changed(void *context)
{
    (void)context;
    vs_settings_runtime_notify(VS_SETTINGS_RUNTIME_VOLUME);
}

int vs_audio_init(void)
{
    int result;
    if (initialized)
        return 0;
    result = audiofocusmanager_init();
    if (result != 0)
        return result;
    memset(&state, 0, sizeof(state));
    memset(source_muted, 0, sizeof(source_muted));
    source_focus_owned = false;
    selected_source = VS_AUDIO_SOURCE_NONE;
    /* 参数恢复和媒体音量应用完成后才允许打开音源，避免启动时先以满音量播放。 */
    int volume;
    result = vs_audio_get_category_volume(VS_AUDIO_VOLUME_MEDIA, &volume);
    if (result == 0) {
        result = hal_audio_set_volume(volume);
    }
    if (result != 0) {
        audiofocusmanager_deinit();
        return result;
    }
    initialized = true;
    hal_audio_set_volume_changed_callback(volume_changed, NULL);
    vs_settings_runtime_notify(VS_SETTINGS_RUNTIME_VOLUME);
    audiofocusmanager_register_focus_callback(VS_AUDIO_FOCUS_RADIO, focus_changed, NULL);
    (void)vs_audio_pcm_policy_init();
    return 0;
}

/* 该兼容入口统一持有收音焦点；数字源 adapter 自管焦点时应改用 set_output_active。 */
int vs_audio_select_source(vs_audio_source_t source)
{
    int result;
    audio_focus_request_t request = {VS_AUDIO_FOCUS_RADIO, FOCUS_MUSIC, FOCUS_GRANTED};
    if (!initialized)
        return -ENODEV;
    if (source != VS_AUDIO_SOURCE_NONE && source != VS_AUDIO_SOURCE_RADIO &&
        !is_digital_source(source))
        return -EINVAL;
    if (source == VS_AUDIO_SOURCE_NONE) {
        if (selected_source == VS_AUDIO_SOURCE_NONE)
            return 0;
        result = stop_route();
        if (result != 0)
            return result;
        selected_source = source;
        state.requested_source = source;
        state.has_focus = false;
        source_focus_owned = false;
        audiofocusmanager_release_focus(VS_AUDIO_FOCUS_RADIO);
        return 0;
    }
    if (source_focus_owned) {
        if (state.active_source == source)
            return 0;
        result = stop_route();
        if (result != 0)
            return result;
        selected_source = source;
        state.requested_source = source;
        return start_route();
    }
    selected_source = source;
    state.last_error = 0;
    result = audiofocusmanager_request_focus(&request);
    if (result == 0)
        result = state.last_error;
    if (result != 0) {
        selected_source = VS_AUDIO_SOURCE_NONE;
        state.requested_source = state.active_source;
        state.has_focus = false;
        audiofocusmanager_release_focus(VS_AUDIO_FOCUS_RADIO);
        state.last_error = result;
    }
    return result;
}

/* adapter 已完成焦点仲裁，此处只管理输出，避免重复申请造成相互抢占。 */
int vs_audio_set_output_active(vs_audio_source_t source, bool active)
{
    int result;
    if (!initialized)
        return -ENODEV;
    if (!is_digital_source(source))
        return -EINVAL;
    if (!active) {
        if (state.active_source != source)
            return 0;
        result = stop_route();
        if (result == 0) {
            state.requested_source = VS_AUDIO_SOURCE_NONE;
            state.has_focus = false;
        }
        return result;
    }
    if (state.active_source == source)
        return source == VS_AUDIO_SOURCE_BLUETOOTH_MUSIC
                   ? hal_audio_set_decoder_gain(BLUETOOTH_MUSIC_DECODER_GAIN)
                   : 0;
    if (state.active_source != VS_AUDIO_SOURCE_NONE)
        return -EBUSY;
    state.requested_source = source;
    result = start_route();
    if (result == 0)
        state.has_focus = true;
    return result;
}

/* 按活动源分别记忆静音；无活动路由时沿用收音默认槽，供后续启动恢复。 */
int vs_audio_set_mute(bool muted)
{
    int result = 0;
    if (!initialized)
        return -ENODEV;
    if (state.active_source == VS_AUDIO_SOURCE_RADIO)
        result = hal_audio_linein_set_mute(muted);
    else if (is_digital_source(state.active_source))
        result = muted ? hal_audio_output_stop() : hal_audio_output_start();
    if (result == 0) {
        vs_audio_source_t source = state.active_source == VS_AUDIO_SOURCE_NONE
                                       ? VS_AUDIO_SOURCE_RADIO
                                       : state.active_source;
        source_muted[source] = muted;
        state.muted = muted;
    }
    state.last_error = result;
    return result;
}

static const vs_setting_e volume_settings[VS_AUDIO_VOLUME_COUNT] = {
    VS_SETTING_MEDIA_VOLUME, VS_SETTING_NAVIGATION_VOLUME,
    VS_SETTING_CALL_VOLUME, VS_SETTING_RING_VOLUME
};

int vs_audio_get_category_volume(vs_audio_volume_type_t type, int *out)
{
    int32_t stored;
    if ((unsigned)type >= VS_AUDIO_VOLUME_COUNT || out == NULL) {
        return -EINVAL;
    }
    int result = vs_setting_read(volume_settings[type], &stored);
    if (result != VS_SETTING_OK) {
        return result == VS_SETTING_ERR_NOT_READY ? -EAGAIN : -EIO;
    }
    *out = (int)stored;
    return 0;
}

int vs_audio_set_category_volume(vs_audio_volume_type_t type, int volume)
{
    int previous;
    if (!initialized) {
        return -ENODEV;
    }
    if ((unsigned)type >= VS_AUDIO_VOLUME_COUNT || volume < 0 || volume > 100) {
        return -EINVAL;
    }
    int result = vs_audio_get_category_volume(type, &previous);
    if (result != 0) {
        return result;
    }
    if (type == VS_AUDIO_VOLUME_MEDIA) {
        result = hal_audio_get_volume(&previous);
        if (result != 0) {
            return result;
        }
        result = hal_audio_set_volume(volume);
        if (result != 0) {
            state.last_error = result;
            return result;
        }
    }
    result = vs_setting_write(volume_settings[type], volume);
    if (result != VS_SETTING_OK) {
        /* 保存失败时恢复媒体输出，不把未记忆的新音量当作成功。 */
        if (type == VS_AUDIO_VOLUME_MEDIA) {
            int rollback = hal_audio_set_volume(previous);
            if (rollback != 0) {
                fprintf(stderr, "[vs_audio] volume rollback failed: %d\n", rollback);
            }
        }
        return result == VS_SETTING_ERR_NOT_READY ? -EAGAIN : -EIO;
    }
    state.last_error = 0;
    return 0;
}

int vs_audio_set_volume(int volume)
{
    return vs_audio_set_category_volume(VS_AUDIO_VOLUME_MEDIA, volume);
}

int vs_audio_get_volume(int *volume)
{
    int result;
    if (!initialized)
        return -ENODEV;
    if (volume == NULL)
        return -EINVAL;
    result = hal_audio_get_volume(volume);
    state.last_error = result;
    return result;
}

void vs_audio_get_status(vs_audio_status_t *status)
{
    if (status != NULL)
        *status = state;
}

/* 先停路由、注销焦点回调，再停止 PCM 线程和焦点管理器。 */
void vs_audio_deinit(void)
{
    if (!initialized)
        return;
    hal_audio_set_volume_changed_callback(NULL, NULL);
    vs_audio_select_source(VS_AUDIO_SOURCE_NONE);
    (void)stop_route();
    audiofocusmanager_unregister_focus_callback(VS_AUDIO_FOCUS_RADIO);
    vs_audio_pcm_policy_deinit();
    audiofocusmanager_deinit();
    initialized = false;
    vs_settings_runtime_notify(VS_SETTINGS_RUNTIME_VOLUME);
}
