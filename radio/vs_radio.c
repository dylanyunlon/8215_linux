/**
 * @file vs_radio.c
 * @brief Radio service facade; preserve middleware frequency units and return values.
 */

#include "vs_radio.h"
#include "../media/vs_media_backend.h"

#include <stddef.h>
#include <errno.h>
#include <string.h>
#include <mw/radio_mw.h>

/** 中间件 reader 线程只提交变化提示，快照在 UI 事件消费时读取。 */
static void radio_changed(int event, const radio_info_t *info, const char *text, void *context)
{
    (void)event;
    (void)info;
    (void)text;
    (void)context;
    vs_media_backend_notify(VS_MEDIA_CHANGED_RADIO);
}

int vs_radio_get_range(int band, vs_radio_range_t *out)
{
    if (out == NULL || band < 0 || (band & ~0x0103) != 0) {
        return -EINVAL;
    }
    vs_radio_range_t range;
    if (VS_RADIO_BAND_IS_FM(band)) {
        radio_get_fm_range(&range.minimum, &range.maximum, &range.step);
    } else {
        radio_get_am_range(&range.minimum, &range.maximum, &range.step);
    }
    if (range.minimum < 0 || range.maximum <= range.minimum || range.step <= 0) {
        return -ENODATA;
    }
    *out = range;
    return 0;
}

int vs_radio_init(int region)
{
    int result = radio_init(region);
    if (result == 0)
        radio_set_callback(radio_changed, NULL);
    return result;
}

void vs_radio_deinit(void)
{
    radio_set_callback(NULL, NULL);
    radio_deinit();
}

/* 按字段复制门面快照，避免把底层结构布局作为应用 ABI。 */
void vs_radio_get_info(vs_radio_info_t *out)
{
    if (out == NULL)
        return;

    radio_info_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    radio_get_info(&tmp);

    out->freq = tmp.freq;
    out->scan_type = tmp.scan_type;
    out->stereo = tmp.stereo;
    out->local = tmp.local;
    out->mute = tmp.mute;
    out->level = tmp.level;
    out->region = tmp.region;
    out->band = tmp.band;
    out->indexof = tmp.indexof;
    memcpy(out->ps, tmp.ps, sizeof(out->ps));
    memcpy(out->rt, tmp.rt, sizeof(out->rt));
    out->pty = tmp.pty;
    out->rds_state = tmp.rds_state;
}

int vs_radio_get_band(void)
{
    return radio_get_band();
}

int vs_radio_get_preset(int band, int *out, int max)
{
    return radio_get_preset((radio_band_t)band, out, max);
}

int vs_radio_set_preset(int band, const int *freqs, int count)
{
    int result = radio_set_preset((radio_band_t)band, freqs, count);
    if (result == 0) {
        vs_media_backend_notify(VS_MEDIA_CHANGED_RADIO);
    }
    return result;
}

bool vs_radio_is_scanning(void)
{
    return radio_is_scanning();
}

int vs_radio_set_mute(bool mute)
{
    return radio_set_mute(mute);
}

int vs_radio_set_local(bool local)
{
    return radio_set_local(local);
}

int vs_radio_prev(void)
{
    return radio_prev();
}
int vs_radio_next(void)
{
    return radio_next();
}
int vs_radio_step_up(void)
{
    return radio_step_up();
}
int vs_radio_step_down(void)
{
    return radio_step_down();
}

int vs_radio_scan(int type)
{
    return radio_scan(type);
}

int vs_radio_scan_as(int count)
{
    return radio_scan_as(count);
}

int vs_radio_scan_stop(void)
{
    return radio_scan_stop();
}

void vs_radio_preset_play(int seconds)
{
    radio_preset_play(seconds);
}

void vs_radio_preset_stop(void)
{
    radio_preset_stop();
}

void vs_radio_set_uiband_freq(int band, int index, int freq_khz)
{
    radio_set_uiband_freq((radio_band_t)band, index, freq_khz);
}

int vs_radio_set_band_restore(int band)
{
    return radio_set_band_restore((radio_band_t)band);
}
