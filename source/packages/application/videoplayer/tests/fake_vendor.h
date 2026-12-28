#ifndef FAKE_VENDOR_H
#define FAKE_VENDOR_H

#ifdef __cplusplus
extern "C" {
#endif

enum { FAKE_PLAY_OK = 0, FAKE_PLAY_ERROR_INFO, FAKE_PLAY_ERROR_STATE, FAKE_PLAY_SILENT, FAKE_PLAY_STOPPED_EARLY };

typedef struct {
    int setup_ok;
    int surface_ok;
    int open_ok;
    int open_needs_scheme;
    int play_mode;
    int play_delay_ms;
    int error_info_type;
    int error_extra;
    int seek_delay_ms;
    int seek_unsupported_info;
    int video_err_in_open;
    int video_err_after_ms;
    int video_err_extra;
    long long duration_us;
    int reset_calls;
    int open_calls;
    int surface_calls;
    int play_calls;
    int pause_calls;
    int resume_calls;
    int stop_calls;
    int seek_calls;
    double last_seek_ms;
    char last_uri[1024];
    int live_players;
} FakeVendor;

FakeVendor *fake_vendor(void);
void fake_vendor_reset(void);
void fake_vendor_emit_state(int state);
void fake_vendor_emit_info(int type, int extra);
void fake_vendor_emit_error(int type, int extra);

typedef struct {
    int created;
    int released;
    int zorder;
    int x, y, w, h;
    int shown;
    int hide_calls;
    int show_calls;
    int last_fmt;
    int last_w, last_h;
    int queued;
    int buf_w, buf_h, buf_fmt;
    int fail_create;
} FakeSurfaceStats;

FakeSurfaceStats *fake_surface_stats(void);
void fake_surface_reset(void);

#ifdef __cplusplus
}
#endif

#endif
