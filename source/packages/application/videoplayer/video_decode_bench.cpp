#define __STDC_CONSTANT_MACROS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/cpu.h>
}

namespace {

double wall_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

double cpu_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

struct Config {
    const char *name;
    int threads;
    int skip_loop;
    int skip_frame;
    int fast;
};

bool run(const char *path, const Config &cfg, int max_frames)
{
    AVFormatContext *fc = nullptr;
    if (avformat_open_input(&fc, path, nullptr, nullptr) < 0) return false;
    if (avformat_find_stream_info(fc, nullptr) < 0) {
        avformat_close_input(&fc);
        return false;
    }
    int vs = -1;
    for (unsigned i = 0; i < fc->nb_streams; i++)
        if (fc->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) { vs = (int)i; break; }
    if (vs < 0) {
        avformat_close_input(&fc);
        return false;
    }
    const AVCodec *codec = avcodec_find_decoder(fc->streams[vs]->codecpar->codec_id);
    AVCodecContext *ctx = codec ? avcodec_alloc_context3(codec) : nullptr;
    if (!ctx) {
        avformat_close_input(&fc);
        return false;
    }
    avcodec_parameters_to_context(ctx, fc->streams[vs]->codecpar);
    ctx->thread_count = cfg.threads;
    ctx->thread_type = FF_THREAD_FRAME;
    ctx->skip_loop_filter = (AVDiscard)cfg.skip_loop;
    ctx->skip_frame = (AVDiscard)cfg.skip_frame;
    if (cfg.fast) ctx->flags2 |= AV_CODEC_FLAG2_FAST;
    if (avcodec_open2(ctx, codec, nullptr) < 0) {
        avcodec_free_context(&ctx);
        avformat_close_input(&fc);
        return false;
    }
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    int frames = 0;
    double first_pts = -1;
    double last_pts = 0;
    const double tb = av_q2d(fc->streams[vs]->time_base);
    double w0 = wall_ms();
    double c0 = cpu_ms();
    while (frames < max_frames && av_read_frame(fc, pkt) >= 0) {
        if (pkt->stream_index == vs && avcodec_send_packet(ctx, pkt) >= 0) {
            while (avcodec_receive_frame(ctx, frame) >= 0) {
                frames++;
                if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                    double t = frame->best_effort_timestamp * tb;
                    if (first_pts < 0) first_pts = t;
                    last_pts = t;
                }
                av_frame_unref(frame);
            }
        }
        av_packet_unref(pkt);
    }
    avcodec_send_packet(ctx, nullptr);
    while (avcodec_receive_frame(ctx, frame) >= 0) {
        frames++;
        if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
            double t = frame->best_effort_timestamp * tb;
            if (first_pts < 0) first_pts = t;
            last_pts = t;
        }
        av_frame_unref(frame);
    }
    double w = wall_ms() - w0;
    double c = cpu_ms() - c0;
    double span = first_pts < 0 ? 0 : last_pts - first_pts;
    printf("%-34s frames=%3d  %5.1f fps  %.2fx realtime  cpu=%3.0f%% of one core\n", cfg.name, frames,
           frames * 1000.0 / w, span * 1000.0 / w, c * 100.0 / w);
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    avformat_close_input(&fc);
    return true;
}

}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <file> [frames]\n", argv[0]);
        return 2;
    }
    int frames = argc > 2 ? atoi(argv[2]) : 150;
#if LIBAVFORMAT_VERSION_MAJOR < 58
    av_register_all();
#endif
    av_log_set_level(AV_LOG_QUIET);
    printf("ffmpeg %s  neon=%d  file=%s\n", av_version_info(), (av_get_cpu_flags() & AV_CPU_FLAG_NEON) ? 1 : 0, argv[1]);
    const Config cfgs[] = {
        {"1 thread", 1, AVDISCARD_DEFAULT, AVDISCARD_DEFAULT, 0},
        {"2 threads", 2, AVDISCARD_DEFAULT, AVDISCARD_DEFAULT, 0},
        {"2 threads, skip non-ref frames", 2, AVDISCARD_DEFAULT, AVDISCARD_NONREF, 0},
        {"2 threads, only fast mode", 2, AVDISCARD_DEFAULT, AVDISCARD_DEFAULT, 1},
        {"2 threads, only no loop filter", 2, AVDISCARD_ALL, AVDISCARD_DEFAULT, 0},
        {"2 threads, no loop filter + fast", 2, AVDISCARD_ALL, AVDISCARD_DEFAULT, 1},
        {"2 threads, both", 2, AVDISCARD_ALL, AVDISCARD_NONREF, 1},
    };
    for (const Config &c : cfgs)
        if (!run(argv[1], c, frames)) {
            fprintf(stderr, "cannot decode %s\n", argv[1]);
            return 1;
        }
    return 0;
}
