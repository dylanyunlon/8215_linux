#include <stdlib.h>
#include <string.h>

#include "video_player.h"

#ifdef HCN_VIDEO_FFMPEG

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/dict.h>
}

#include "video_ffcompat.h"

namespace {

int channel_count(const AVCodecParameters *cp)
{
#ifdef HCN_FF_NEW_CHLAYOUT
    return cp->ch_layout.nb_channels;
#else
    return cp->channels;
#endif
}

void copy_name(char *dst, size_t cap, const char *src)
{
    if (!src) src = "";
    strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
}

}

int video_player_probe(const char *path, VideoMediaInfo *info)
{
    if (!path || !info) return -1;
    memset(info, 0, sizeof(*info));
    av_log_set_level(AV_LOG_QUIET);

#if LIBAVFORMAT_VERSION_INT < AV_VERSION_INT(58, 9, 100)
    av_register_all();
#endif

    AVFormatContext *fc = nullptr;
    AVDictionary *opts = nullptr;
    av_dict_set(&opts, "probesize", "2097152", 0);
    av_dict_set(&opts, "analyzeduration", "2000000", 0);
    int rc = avformat_open_input(&fc, path, nullptr, &opts);
    av_dict_free(&opts);
    if (rc < 0) return -1;
    bool header_complete = fc->nb_streams > 0 && fc->duration > 0;
    for (unsigned i = 0; i < fc->nb_streams && header_complete; i++) {
        AVCodecParameters *cp = fc->streams[i]->codecpar;
        if (cp->codec_type == AVMEDIA_TYPE_VIDEO) {
            if (cp->codec_id == AV_CODEC_ID_NONE || cp->width <= 0 || cp->height <= 0) header_complete = false;
        } else if (cp->codec_type == AVMEDIA_TYPE_AUDIO) {
            if (cp->codec_id == AV_CODEC_ID_NONE || cp->sample_rate <= 0 || channel_count(cp) <= 0)
                header_complete = false;
        }
    }
    if (!header_complete) {
        AVDictionary **sopts = (AVDictionary **)calloc(fc->nb_streams ? fc->nb_streams : 1, sizeof(AVDictionary *));
        if (sopts) {
            for (unsigned i = 0; i < fc->nb_streams; i++) {
                av_dict_set(&sopts[i], "threads", "1", 0);
                av_dict_set(&sopts[i], "skip_frame", "nonkey", 0);
            }
        }
        avformat_find_stream_info(fc, sopts);
        if (sopts) {
            for (unsigned i = 0; i < fc->nb_streams; i++) av_dict_free(&sopts[i]);
            free(sopts);
        }
    }
    long long container_bps = fc->bit_rate;
    if (container_bps <= 0 && fc->duration > 0 && fc->pb) {
        int64_t size = avio_size(fc->pb);
        if (size > 0) container_bps = (long long)((double)size * 8.0 * AV_TIME_BASE / (double)fc->duration);
    }

    copy_name(info->container, sizeof(info->container), fc->iformat ? fc->iformat->name : "");
    if (fc->duration > 0) info->duration_ms = fc->duration / (AV_TIME_BASE / 1000);

    int video_index = -1;
    int audio_index = -1;
    for (unsigned i = 0; i < fc->nb_streams; i++) {
        AVStream *st = fc->streams[i];
        AVCodecParameters *cp = st->codecpar;
        if (cp->codec_type == AVMEDIA_TYPE_VIDEO && video_index < 0 &&
            !(st->disposition & AV_DISPOSITION_ATTACHED_PIC))
            video_index = (int)i;
        else if (cp->codec_type == AVMEDIA_TYPE_AUDIO && audio_index < 0)
            audio_index = (int)i;
    }

    if (video_index < 0 && info->container[0] &&
        (strncmp(info->container, "mpeg", 4) == 0 || strncmp(info->container, "mpegts", 6) == 0))
        info->probe_incomplete = 1;

    long long audio_bps = 0;
    if (audio_index >= 0) {
        AVCodecParameters *cp = fc->streams[audio_index]->codecpar;
        info->has_audio = 1;
        copy_name(info->audio_codec, sizeof(info->audio_codec), avcodec_get_name(cp->codec_id));
        info->audio_rate = cp->sample_rate;
        info->audio_channels = channel_count(cp);
        audio_bps = cp->bit_rate;
        info->audio_bitrate_kbps = (int)(audio_bps / 1000);
    }

    if (video_index >= 0) {
        AVStream *st = fc->streams[video_index];
        AVCodecParameters *cp = st->codecpar;
        info->has_video = 1;
        copy_name(info->video_codec, sizeof(info->video_codec), avcodec_get_name(cp->codec_id));
        info->width = cp->width;
        info->height = cp->height;
        AVRational fr = av_guess_frame_rate(fc, st, nullptr);
        if (fr.num > 0 && fr.den > 0) info->fps_x100 = (int)((long long)fr.num * 100 / fr.den);
        long long bps = cp->bit_rate;
        if (bps <= 0 && container_bps > 0) bps = container_bps - audio_bps;
        if (bps > 0) info->video_bitrate_kbps = (int)(bps / 1000);
    }

    avformat_close_input(&fc);
    return 0;
}

#else

int video_player_probe(const char *path, VideoMediaInfo *info)
{
    (void)path;
    if (info) memset(info, 0, sizeof(*info));
    return -1;
}

#endif
