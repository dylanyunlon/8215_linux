#ifndef VIDEO_INTERNAL_H
#define VIDEO_INTERNAL_H

#include "video_player.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    VENDOR_INFO_FILE_SEEK_UNSUPPORTED = 0,
    VENDOR_INFO_VIDEO_DATA_ERROR = 1,
    VENDOR_INFO_AUDIO_DATA_ERROR = 2,
    VENDOR_INFO_SEEK_COMPLETE = 3
};

enum {
    VENDOR_ERROR_UNKNOWN = 0,
    VENDOR_ERROR_SERVER_DIED = 1
};

enum {
    VENDOR_UNSUPPORTED_CODE_MAX = 12
};

VideoReason video_reason_from_unsupported_code(int code);
VideoReason video_reason_from_info(int info_type, int extra, int *detail);
VideoReason video_reason_from_error(int error_type, int extra, int *detail);

int video_codec_listed(const char *list, const char *codec);
VideoReason video_caps_check(const VideoMediaInfo *info, const char *video_codecs,
                             const char *audio_codecs, const VideoLimits *limits, int *detail);

#ifdef __cplusplus
}
#endif

#endif
