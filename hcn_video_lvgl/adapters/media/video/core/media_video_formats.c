#include <ctype.h>
#include <string.h>

#include "../media_video_scan.h"

static const mv_format_t formats[] = {
    {"mp4", "mov", "h264,mpeg4,hevc,h263,mjpeg"},
    {"m4v", "mov", "h264,mpeg4,hevc"},
    {"mov", "mov", "h264,mpeg4,mjpeg,h263"},
    {"3gp", "mov", "h263,h264,mpeg4"},
    {"avi", "avi", "mpeg4,msmpeg4v3,mjpeg,h264,wmv3,vc1"},
    {"mkv", "matroska", "h264,hevc,mpeg4,vp8,mpeg2video,vc1"},
    {"webm", "matroska", "vp8"},
    {"flv", "flv", "vp6f,h264,vp6"},
    {"ts", "mpegts", "h264,mpeg2video,hevc,mpeg4"},
    {"mpg", "mpegps", "mpeg1video,mpeg2video"},
    {"mpeg", "mpegps", "mpeg1video,mpeg2video"},
    {"vob", "mpegps", "mpeg2video"},
    {"wmv", "asf", "wmv1,wmv2,wmv3,vc1"},
    {"asf", "asf", "wmv1,wmv2,wmv3,vc1,msmpeg4v3"},
    {"rm", "rm", "rv30,rv40"},
    {"rmvb", "rm", "rv30,rv40"}
};

const mv_format_t *mv_formats(int *count)
{
    if (count) *count = (int)(sizeof(formats) / sizeof(formats[0]));
    return formats;
}

bool mv_is_video_file(const char *name)
{
    char ext[8];
    const char *dot = name ? strrchr(name, '.') : NULL;
    size_t n;
    size_t i;
    if (!dot || !dot[1]) return false;
    n = strlen(dot + 1);
    if (n >= sizeof(ext)) return false;
    for (i = 0; i < n; i++) ext[i] = (char)tolower((unsigned char)dot[1 + i]);
    ext[n] = '\0';
    for (i = 0; i < sizeof(formats) / sizeof(formats[0]); i++)
        if (strcmp(ext, formats[i].ext) == 0) return true;
    return false;
}
