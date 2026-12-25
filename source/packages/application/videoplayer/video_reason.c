#include "video_internal.h"

static const char *const reason_names[VIDEO_REASON_COUNT] = {
    "none",
    "open_failed",
    "no_video_stream",
    "video_resolution",
    "video_bitrate",
    "video_framerate",
    "video_codec",
    "video_profile",
    "video_parser",
    "audio_bitrate",
    "audio_samplerate",
    "audio_codec",
    "audio_profile",
    "audio_channels",
    "audio_parser",
    "seek_unsupported",
    "video_data",
    "audio_data",
    "decoder_error",
    "server_died",
    "surface",
    "audio_device",
    "backend_unavailable"
};

static const char *const state_names[] = {
    "idle", "opening", "ready", "playing", "paused", "stopped", "ended", "error"
};

const char *video_reason_name(VideoReason reason)
{
    if ((int)reason < 0 || (int)reason >= VIDEO_REASON_COUNT) return "unknown";
    return reason_names[reason];
}

const char *video_state_name(VideoState state)
{
    if ((int)state < 0 || (int)state > (int)VIDEO_STATE_ERROR) return "unknown";
    return state_names[state];
}

VideoReason video_reason_from_unsupported_code(int code)
{
    switch (code) {
    case 0: return VIDEO_REASON_SEEK_UNSUPPORTED;
    case 1: return VIDEO_REASON_VIDEO_RESOLUTION;
    case 2: return VIDEO_REASON_VIDEO_BITRATE;
    case 3: return VIDEO_REASON_VIDEO_FRAMERATE;
    case 4: return VIDEO_REASON_VIDEO_CODEC;
    case 5: return VIDEO_REASON_VIDEO_PROFILE;
    case 6: return VIDEO_REASON_VIDEO_PARSER;
    case 7: return VIDEO_REASON_AUDIO_BITRATE;
    case 8: return VIDEO_REASON_AUDIO_SAMPLERATE;
    case 9: return VIDEO_REASON_AUDIO_CODEC;
    case 10: return VIDEO_REASON_AUDIO_PROFILE;
    case 11: return VIDEO_REASON_AUDIO_CHANNELS;
    case 12: return VIDEO_REASON_AUDIO_PARSER;
    default: return VIDEO_REASON_NONE;
    }
}

static VideoReason from_packed(int extra, VideoReason fallback_video, VideoReason fallback_audio,
                               int *detail)
{
    int is_audio = (extra >> 24) & 0xff;
    int code = extra & 0xffff;
    if (detail) *detail = code;
    return is_audio ? fallback_audio : fallback_video;
}

VideoReason video_reason_from_info(int info_type, int extra, int *detail)
{
    VideoReason r;
    if (detail) *detail = extra;
    switch (info_type) {
    case VENDOR_INFO_FILE_SEEK_UNSUPPORTED:
        return VIDEO_REASON_SEEK_UNSUPPORTED;
    case VENDOR_INFO_VIDEO_DATA_ERROR:
    case VENDOR_INFO_AUDIO_DATA_ERROR:
        if (extra >= 0 && extra <= VENDOR_UNSUPPORTED_CODE_MAX) {
            r = video_reason_from_unsupported_code(extra);
            if (r != VIDEO_REASON_NONE) return r;
        }
        if (info_type == VENDOR_INFO_VIDEO_DATA_ERROR)
            return from_packed(extra, VIDEO_REASON_VIDEO_DATA, VIDEO_REASON_AUDIO_DATA, detail);
        return from_packed(extra, VIDEO_REASON_AUDIO_DATA, VIDEO_REASON_AUDIO_DATA, detail);
    default:
        return VIDEO_REASON_NONE;
    }
}

VideoReason video_reason_from_error(int error_type, int extra, int *detail)
{
    VideoReason r;
    if (detail) *detail = extra;
    if (error_type == VENDOR_ERROR_SERVER_DIED) return VIDEO_REASON_SERVER_DIED;
    if (extra >= 0 && extra <= VENDOR_UNSUPPORTED_CODE_MAX) {
        r = video_reason_from_unsupported_code(extra);
        if (r != VIDEO_REASON_NONE) return r;
    }
    return from_packed(extra, VIDEO_REASON_VIDEO_DATA, VIDEO_REASON_AUDIO_DATA, detail);
}
