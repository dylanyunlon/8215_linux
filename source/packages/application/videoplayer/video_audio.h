#ifndef VIDEO_AUDIO_H
#define VIDEO_AUDIO_H

#include <stdint.h>
#include <string>

class AudioSink {
public:
    virtual ~AudioSink() {}
    virtual bool open(int rate, int channels) = 0;
    virtual int write(const int16_t *samples, int frames) = 0;
    virtual int delay_ms() = 0;
    virtual void pause(bool on) = 0;
    virtual void flush() = 0;
    virtual void abort() = 0;
    virtual void close() = 0;
};

typedef AudioSink *(*AudioSinkFactory)(const std::string &device);

AudioSink *video_alsa_create(const std::string &device);

#endif
