#include "video_audio.h"

#ifdef HCN_VIDEO_ALSA

#include <alsa/asoundlib.h>
#include <new>

namespace {

class AlsaSink : public AudioSink {
public:
    explicit AlsaSink(const std::string &device) : device_(device), pcm_(nullptr), channels_(2), rate_(44100) {}

    ~AlsaSink() override { close(); }

    bool open(int rate, int channels) override
    {
        if (pcm_) return true;
        if (snd_pcm_open(&pcm_, device_.c_str(), SND_PCM_STREAM_PLAYBACK, 0) < 0) {
            pcm_ = nullptr;
            return false;
        }
        if (snd_pcm_set_params(pcm_, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                               (unsigned)channels, (unsigned)rate, 1, 250000) < 0) {
            snd_pcm_close(pcm_);
            pcm_ = nullptr;
            return false;
        }
        rate_ = rate;
        channels_ = channels;
        return true;
    }

    int write(const int16_t *samples, int frames) override
    {
        if (!pcm_) return -1;
        int done = 0;
        while (done < frames) {
            snd_pcm_sframes_t n = snd_pcm_writei(pcm_, samples + (size_t)done * channels_,
                                                 (snd_pcm_uframes_t)(frames - done));
            if (n == -EPIPE || n == -ESTRPIPE || n == -EINTR) {
                if (snd_pcm_recover(pcm_, (int)n, 1) < 0) return -1;
                continue;
            }
            if (n < 0) return -1;
            done += (int)n;
        }
        return done;
    }

    int delay_ms() override
    {
        snd_pcm_sframes_t d = 0;
        if (!pcm_ || snd_pcm_delay(pcm_, &d) < 0 || d < 0) return 0;
        return (int)((long long)d * 1000 / rate_);
    }

    void pause(bool on) override
    {
        if (!pcm_) return;
        if (snd_pcm_pause(pcm_, on ? 1 : 0) < 0) {
            if (on) snd_pcm_drop(pcm_);
            else snd_pcm_prepare(pcm_);
        }
    }

    void flush() override
    {
        if (!pcm_) return;
        snd_pcm_drop(pcm_);
        snd_pcm_prepare(pcm_);
    }

    void abort() override
    {
        if (pcm_) snd_pcm_drop(pcm_);
    }

    void close() override
    {
        if (!pcm_) return;
        snd_pcm_drop(pcm_);
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
    }

private:
    std::string device_;
    snd_pcm_t *pcm_;
    int channels_;
    int rate_;
};

}

AudioSink *video_alsa_create(const std::string &device)
{
    return new (std::nothrow) AlsaSink(device);
}

#else

AudioSink *video_alsa_create(const std::string &device)
{
    (void)device;
    return nullptr;
}

#endif
