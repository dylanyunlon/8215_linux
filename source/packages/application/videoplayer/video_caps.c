#include <string.h>

#include "video_internal.h"

int video_codec_listed(const char *list, const char *codec)
{
    size_t n;
    const char *p;
    if (!list || !*list) return 1;
    if (!codec || !*codec) return 0;
    n = strlen(codec);
    p = list;
    while (*p) {
        const char *e = strchr(p, ',');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && strncmp(p, codec, n) == 0) return 1;
        if (!e) break;
        p = e + 1;
    }
    return 0;
}

static int over(int value, int limit)
{
    return limit > 0 && value > limit;
}

VideoReason video_caps_check(const VideoMediaInfo *info, const char *video_codecs,
                             const char *audio_codecs, const VideoLimits *limits, int *detail)
{
    int d = 0;
    VideoReason r = VIDEO_REASON_NONE;
    if (!info) return VIDEO_REASON_OPEN_FAILED;
    if (!info->has_video) {
        r = VIDEO_REASON_NO_VIDEO_STREAM;
    } else if (!video_codec_listed(video_codecs, info->video_codec)) {
        r = VIDEO_REASON_VIDEO_CODEC;
    } else if (limits && (over(info->width, limits->max_width) || over(info->height, limits->max_height))) {
        r = VIDEO_REASON_VIDEO_RESOLUTION;
        d = (info->width << 16) | (info->height & 0xffff);
    } else if (limits && over(info->fps_x100, limits->max_fps * 100)) {
        r = VIDEO_REASON_VIDEO_FRAMERATE;
        d = info->fps_x100;
    } else if (limits && over(info->video_bitrate_kbps, limits->max_bitrate_kbps)) {
        r = VIDEO_REASON_VIDEO_BITRATE;
        d = info->video_bitrate_kbps;
    } else if (info->has_audio && !video_codec_listed(audio_codecs, info->audio_codec)) {
        r = VIDEO_REASON_AUDIO_CODEC;
    }
    if (detail) *detail = d;
    return r;
}
