/**
 * @file vs_dvr.c
 * @brief DVR service facade; convert middleware snapshots to public VS structures.
 */

#include "vs_dvr.h"

#include <stddef.h>
#include <string.h>
#include <mw/dvr_mw.h>

int vs_dvr_detect(void)
{
    return dvr_detect();
}
bool vs_dvr_is_active(void)
{
    return dvr_is_active() != 0;
}
int vs_dvr_init(void)
{
    return dvr_init();
}
void vs_dvr_deinit(void)
{
    dvr_deinit();
}

int vs_dvr_set_preview(int x, int y, int w, int h, int fmt)
{
    return dvr_set_preview(x, y, w, h, (dvr_fmt_t)fmt);
}

int vs_dvr_start(void)
{
    return dvr_start();
}
int vs_dvr_stop(void)
{
    return dvr_stop();
}
int vs_dvr_set_preview_visible(int on)
{
    return dvr_set_preview_visible(on);
}

int vs_dvr_get_preview_rgba(uint8_t *dst, uint32_t stride, uint32_t w, uint32_t h)
{
    return dvr_get_preview_rgba(dst, stride, w, h);
}

uint32_t vs_dvr_get_frame_seq(void)
{
    return dvr_get_frame_seq();
}

int vs_dvr_snapshot(const char *path)
{
    return dvr_snapshot(path);
}
int vs_dvr_record_start(const char *path)
{
    return dvr_record_start(path);
}
int vs_dvr_record_stop(void)
{
    return dvr_record_stop();
}

int vs_dvr_view_switch(int mode)
{
    return dvr_view_switch(mode);
}
int vs_dvr_get_view_mode(void)
{
    return dvr_get_view_mode();
}

int vs_dvr_req_id(void)
{
    return dvr_req_id();
}
int vs_dvr_get_id(char *out, uint32_t size)
{
    return dvr_get_id(out, size);
}
int vs_dvr_req_status(void)
{
    return dvr_req_status();
}

/* 将底层状态转换为门面快照；文件计数按 VS 模式数逐项复制。 */
void vs_dvr_get_status(vs_dvr_status_t *out)
{
    if (out == NULL)
        return;

    dvr_status_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    dvr_get_status(&tmp);

    out->online = tmp.online;
    out->running = tmp.running;
    out->view_mode = tmp.view_mode;
    out->sd = tmp.sd;
    out->rec = tmp.rec;
    out->lock = tmp.lock;
    out->sd_full = tmp.sd_full;
    out->sd_err = tmp.sd_err;
    out->mic = tmp.mic;
    out->list_ready = tmp.list_ready;
    for (int i = 0; i < VS_DVR_MODE_NUM; i++) {
        out->file_count[i] = tmp.file_count[i];
    }
    out->frame_seq = tmp.frame_seq;
    out->decode_ok = tmp.decode_ok;
    out->decode_fail = tmp.decode_fail;
    out->bad_frames = tmp.bad_frames;
    memcpy(out->version, tmp.version, sizeof(out->version));
    out->loop_min = tmp.loop_min;
}

int vs_dvr_get_list(int mode)
{
    return dvr_get_list(mode);
}
bool vs_dvr_is_filelist_ready(void)
{
    return dvr_is_filelist_ready() != 0;
}
void vs_dvr_clear_skip_jpeg(void)
{
    dvr_clear_skip_jpeg();
}

int vs_dvr_get_file_count(int mode)
{
    return dvr_get_file_count(mode);
}

/* 只在底层查询成功后写输出，错误时保留调用方原有数据。 */
int vs_dvr_get_file(int mode, uint16_t index, vs_dvr_file_t *out)
{
    if (out == NULL)
        return -1;

    dvr_file_t tmp;
    int r = dvr_get_file(mode, index, &tmp);
    if (r != 0)
        return r;

    memcpy(out->name, tmp.name, sizeof(out->name));
    out->file_no = tmp.file_no;
    out->year = tmp.year;
    out->mon = tmp.mon;
    out->day = tmp.day;
    out->hour = tmp.hour;
    out->min = tmp.min;
    out->sec = tmp.sec;
    out->locked = tmp.locked;
    return 0;
}

int vs_dvr_pb_start(int mode, uint16_t index)
{
    return dvr_pb_start(mode, index);
}
int vs_dvr_pb_pause(void)
{
    return dvr_pb_pause();
}
int vs_dvr_pb_stop(void)
{
    return dvr_pb_stop();
}
int vs_dvr_pb_ff(void)
{
    return dvr_pb_ff();
}
int vs_dvr_pb_fb(void)
{
    return dvr_pb_fb();
}

int vs_dvr_set_loop_time(uint8_t min)
{
    return dvr_set_loop_time(min);
}
int vs_dvr_format(void)
{
    return dvr_format();
}
int vs_dvr_restore_default(void)
{
    return dvr_restore_default();
}
int vs_dvr_set_mic(uint8_t onoff)
{
    return dvr_set_mic(onoff);
}
int vs_dvr_set_stamp(uint8_t onoff)
{
    return dvr_set_stamp(onoff);
}
int vs_dvr_del_file(int mode, uint16_t index)
{
    return dvr_del_file(mode, index);
}
int vs_dvr_set_time(const struct tm *t)
{
    return dvr_set_time(t);
}

int vs_dvr_get_tf_capacity(uint32_t *used_mb, uint32_t *total_mb)
{
    return dvr_get_tf_capacity(used_mb, total_mb);
}

