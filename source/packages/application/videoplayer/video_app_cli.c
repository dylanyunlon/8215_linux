#define _GNU_SOURCE
#include <ctype.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "atcsurface.h"
#include "video_player.h"

typedef struct {
    pthread_mutex_t m;
    pthread_cond_t cv;
    VideoState state;
    VideoReason reason;
    int reason_detail;
    int reason_events;
    long frames;
    long long last_pts;
    long long t0;
    int quiet;
} Cli;

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void on_alarm(int sig)
{
    static const char msg[] = "WATCHDOG fired, exiting\n";
    (void)sig;
    (void)!write(1, msg, sizeof(msg) - 1);
    _exit(3);
}

static void on_state(VideoState s, void *u)
{
    Cli *c = (Cli *)u;
    pthread_mutex_lock(&c->m);
    c->state = s;
    pthread_cond_broadcast(&c->cv);
    pthread_mutex_unlock(&c->m);
    if (!c->quiet) printf("EVENT t=%lld state=%s\n", now_ms() - c->t0, video_state_name(s));
}

static void on_reason(VideoReason r, int detail, void *u)
{
    Cli *c = (Cli *)u;
    pthread_mutex_lock(&c->m);
    c->reason = r;
    c->reason_detail = detail;
    c->reason_events++;
    pthread_mutex_unlock(&c->m);
    printf("EVENT t=%lld reason=%s detail=%d\n", now_ms() - c->t0, video_reason_name(r), detail);
}

static void on_frame(const VideoFrame *f, void *u)
{
    Cli *c = (Cli *)u;
    pthread_mutex_lock(&c->m);
    c->frames++;
    c->last_pts = f->pts_ms;
    pthread_mutex_unlock(&c->m);
}

static int wait_state_in(Cli *c, int timeout_ms, int mask)
{
    struct timespec dl;
    int rc = 0;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += timeout_ms / 1000;
    dl.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (dl.tv_nsec >= 1000000000L) {
        dl.tv_sec++;
        dl.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&c->m);
    while (!((1 << c->state) & mask) && rc == 0)
        rc = pthread_cond_timedwait(&c->cv, &c->m, &dl);
    rc = ((1 << c->state) & mask) ? 1 : 0;
    pthread_mutex_unlock(&c->m);
    return rc;
}

static void print_info(const VideoMediaInfo *mi)
{
    printf("INFO container=%s video=%s %dx%d fps=%d.%02d vbr=%dkbps audio=%s %dHz %dch abr=%dkbps dur=%lldms\n",
           mi->container, mi->has_video ? mi->video_codec : "none", mi->width, mi->height,
           mi->fps_x100 / 100, mi->fps_x100 % 100, mi->video_bitrate_kbps,
           mi->has_audio ? mi->audio_codec : "none", mi->audio_rate, mi->audio_channels,
           mi->audio_bitrate_kbps, (long long)mi->duration_ms);
}

static void print_status(VideoPlayer *p, Cli *c)
{
    pthread_mutex_lock(&c->m);
    long frames = c->frames;
    long long pts = c->last_pts;
    pthread_mutex_unlock(&c->m);
    printf("STATUS state=%s backend=%d pos=%d dur=%d frames=%ld last_pts=%lld\n",
           video_state_name(video_player_get_state(p)), (int)video_player_get_backend(p),
           video_player_get_position_ms(p), video_player_get_duration_ms(p), frames, pts);
    {
        VideoStats st;
        if (video_player_get_stats(p, &st) == 0)
            printf("STATS decoded=%d rendered=%d dropped=%d level=%d late_avg=%dms late_max=%dms sws=%dus cb=%dus\n",
                   st.decoded, st.rendered, st.dropped, st.degrade_level, st.late_avg_ms, st.late_max_ms,
                   st.sws_us_avg, st.cb_us_avg);
    }
}

static int run_command(VideoPlayer *p, Cli *c, char *cmd, int timeout_ms, int *quit)
{
    char *arg = cmd;
    while (*arg && !isspace((unsigned char)*arg)) arg++;
    if (*arg) *arg++ = '\0';
    while (*arg && isspace((unsigned char)*arg)) arg++;
    int rc = 0;
    if (!strcmp(cmd, "play")) rc = video_player_play(p);
    else if (!strcmp(cmd, "pause")) rc = video_player_pause(p);
    else if (!strcmp(cmd, "resume")) rc = video_player_resume(p);
    else if (!strcmp(cmd, "stop")) rc = video_player_stop(p);
    else if (!strcmp(cmd, "seek")) rc = video_player_seek(p, atoi(arg));
    else if (!strcmp(cmd, "show")) rc = video_player_show(p);
    else if (!strcmp(cmd, "hide")) rc = video_player_hide(p);
    else if (!strcmp(cmd, "sleep")) usleep((useconds_t)atoi(arg) * 1000);
    else if (!strcmp(cmd, "status")) print_status(p, c);
    else if (!strcmp(cmd, "wait-end")) {
        int t = *arg ? atoi(arg) : timeout_ms;
        int mask = (1 << VIDEO_STATE_ENDED) | (1 << VIDEO_STATE_ERROR) | (1 << VIDEO_STATE_STOPPED);
        rc = wait_state_in(c, t, mask) ? 0 : -1;
    } else if (!strcmp(cmd, "quit")) *quit = 1;
    else if (*cmd) {
        printf("ERROR unknown command: %s\n", cmd);
        rc = -1;
    }
    printf("CMD %s %s rc=%d\n", cmd, arg, rc);
    return rc;
}

static void usage(void)
{
    printf("usage: video_app_cli [-p auto|hw|soft] [-s frame|surface] [-F surface_format] [-w x,y,w,h]\n"
           "                     [-z zorder] [-a audio_device] [-S w,h,fps,kbps] [-H w,h,fps,kbps] [-L fast_pixels] [-c \"cmd;cmd\"] [-t timeout_ms] [-i] [-q] file\n"
           "commands: play pause resume stop seek <ms> sleep <ms> status show hide wait-end [ms] quit\n");
}

static int parse_surface_fmt(const char *s)
{
    if (!strcmp(s, "nv12")) return ATC_PIX_FMT_NV12;
    if (!strcmp(s, "yuv420")) return ATC_PIX_FMT_YUV420;
    if (!strcmp(s, "rgb565")) return ATC_PIX_FMT_RGB565;
    if (!strcmp(s, "rgb8888")) return ATC_PIX_FMT_RGB8888;
    if (!strcmp(s, "argb8888")) return ATC_PIX_FMT_ARGB8888;
    return -1;
}

int main(int argc, char **argv)
{
    VideoPlayerConfig cfg;
    Cli cli;
    const char *script = NULL;
    const char *file = NULL;
    int timeout_ms = 600000;
    int info_only = 0;
    int opt;
    video_player_config_default(&cfg);
    memset(&cli, 0, sizeof(cli));
    pthread_mutex_init(&cli.m, NULL);
    pthread_cond_init(&cli.cv, NULL);

    while ((opt = getopt(argc, argv, "p:s:F:w:z:a:c:t:S:H:L:iqh")) != -1) {
        switch (opt) {
        case 'p':
            cfg.prefer = !strcmp(optarg, "hw") ? VIDEO_PREFER_HW
                       : !strcmp(optarg, "soft") ? VIDEO_PREFER_SOFT : VIDEO_PREFER_AUTO;
            break;
        case 's':
            cfg.soft_sink = !strcmp(optarg, "surface") ? VIDEO_SOFT_SINK_SURFACE : VIDEO_SOFT_SINK_FRAME;
            break;
        case 'F':
            cfg.soft_pix_fmt = parse_surface_fmt(optarg);
            if (cfg.soft_pix_fmt < 0) {
                usage();
                return 2;
            }
            break;
        case 'w':
            if (sscanf(optarg, "%d,%d,%d,%d", &cfg.window_x, &cfg.window_y, &cfg.window_w, &cfg.window_h) != 4) {
                usage();
                return 2;
            }
            break;
        case 'z': cfg.zorder = atoi(optarg); break;
        case 'a': cfg.audio_device = optarg; break;
        case 'L': cfg.soft_fast_pixels = atoi(optarg); break;
        case 'S':
            if (sscanf(optarg, "%d,%d,%d,%d", &cfg.soft_limits.max_width, &cfg.soft_limits.max_height,
                       &cfg.soft_limits.max_fps, &cfg.soft_limits.max_bitrate_kbps) != 4) {
                usage();
                return 2;
            }
            break;
        case 'H':
            if (sscanf(optarg, "%d,%d,%d,%d", &cfg.hw_limits.max_width, &cfg.hw_limits.max_height,
                       &cfg.hw_limits.max_fps, &cfg.hw_limits.max_bitrate_kbps) != 4) {
                usage();
                return 2;
            }
            break;
        case 'c': script = optarg; break;
        case 't': timeout_ms = atoi(optarg); break;
        case 'i': info_only = 1; break;
        case 'q': cli.quiet = 1; break;
        default:
            usage();
            return 2;
        }
    }
    if (optind >= argc) {
        usage();
        return 2;
    }
    file = argv[optind];
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGALRM, on_alarm);
    alarm((unsigned)(timeout_ms / 1000 + 60));

    VideoMediaInfo mi;
    int probed = video_player_probe(file, &mi) == 0;
    if (probed) {
        print_info(&mi);
        VideoBackend kind;
        VideoReason why;
        int rc = video_player_check(&cfg, &mi, &kind, &why);
        printf("CHECK ok=%d backend=%d reason=%s\n", rc == 0, (int)kind, video_reason_name(why));
    } else {
        printf("INFO probe_failed\n");
    }
    if (info_only) return probed ? 0 : 1;

    cli.t0 = now_ms();
    VideoPlayer *p = video_player_create(&cfg);
    if (!p) return 1;
    video_player_set_state_callback(p, on_state, &cli);
    video_player_set_reason_callback(p, on_reason, &cli);
    video_player_set_frame_callback(p, on_frame, &cli, VIDEO_PIX_RGB565, 0, 0);
    video_player_show(p);

    int exit_code = 0;
    if (video_player_open(p, file) != 0) {
        printf("RESULT file=%s open=fail reason=%s state=%s\n", file,
               video_reason_name(video_player_get_reason(p)),
               video_state_name(video_player_get_state(p)));
        video_player_destroy(p);
        return 1;
    }
    printf("OPEN backend=%d dur=%d\n", (int)video_player_get_backend(p), video_player_get_duration_ms(p));

    int quit = 0;
    if (script) {
        char *copy = strdup(script);
        char *save = NULL;
        for (char *tok = strtok_r(copy, ";", &save); tok && !quit; tok = strtok_r(NULL, ";", &save)) {
            while (*tok && isspace((unsigned char)*tok)) tok++;
            if (run_command(p, &cli, tok, timeout_ms, &quit) != 0 &&
                (!strncmp(tok, "play", 4) || !strncmp(tok, "wait-end", 8)))
                exit_code = 1;
        }
        free(copy);
    } else {
        char line[256];
        printf("ready\n");
        while (!quit && fgets(line, sizeof(line), stdin)) {
            line[strcspn(line, "\r\n")] = '\0';
            run_command(p, &cli, line, timeout_ms, &quit);
        }
    }

    VideoState st = video_player_get_state(p);
    VideoReason rs = video_player_get_reason(p);
    pthread_mutex_lock(&cli.m);
    long frames = cli.frames;
    long long pts = cli.last_pts;
    pthread_mutex_unlock(&cli.m);
    printf("RESULT file=%s open=ok backend=%d state=%s reason=%s frames=%ld last_pts=%lld pos=%d dur=%d\n",
           file, (int)video_player_get_backend(p), video_state_name(st), video_reason_name(rs),
           frames, pts, video_player_get_position_ms(p), video_player_get_duration_ms(p));
    if (st == VIDEO_STATE_ERROR) exit_code = 1;
    video_player_destroy(p);
    return exit_code;
}
