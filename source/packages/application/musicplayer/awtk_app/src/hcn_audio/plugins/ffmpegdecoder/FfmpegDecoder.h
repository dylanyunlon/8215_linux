

#pragma once

#include "../sdk/constants.h"
#include "../sdk/IDecoder.h"
#include "../sdk/IDataStream.h"

extern "C" {
    #pragma warning(push, 0)
    #include <libavformat/avio.h>
    #include <libavformat/avformat.h>
    #include <libavcodec/avcodec.h>
    #include <libavcodec/version.h>
    #include <libavutil/samplefmt.h>
    #include <libavutil/audio_fifo.h>
    #include <libswresample/swresample.h>
    #pragma warning(pop)
}

#include <stddef.h>

#if LIBAVCODEC_VERSION_MAJOR >= 59
using AVCodecCompat = const AVCodec;
#else
using AVCodecCompat = AVCodec;
#endif

using namespace hcnau::core::sdk;

class FfmpegDecoder: public hcnau::core::sdk::IDecoder {
    public:
        FfmpegDecoder();
        ~FfmpegDecoder();

        void Release() override;
        double SetPosition(double seconds) override;
        bool GetBuffer(IBuffer *buffer) override;
        double GetDuration() override;
        bool Open(hcnau::core::sdk::IDataStream *stream) override;
        bool Exhausted() override;
        void SetPreferredSampleRate(int rate) override { this->preferredSampleRate = rate; }

        IDataStream* Stream() { return this->stream; }

    private:
        void Reset();
        AVFrame* AllocFrame(AVFrame* original, AVSampleFormat format, int sampleRate, int frameSize = -1);
        bool RefillFifoQueue();
        bool DrainResamplerToFifoQueue();
        bool ReadFromFifoAndWriteToBuffer(IBuffer* buffer);
        bool InitializeResampler();
        bool ReadSendAndReceivePacket(AVPacket* packet);
        void FlushAndFinalizeDecoder();

        hcnau::core::sdk::IDataStream* stream;
        AVIOContext* ioContext;
        AVAudioFifo* outputFifo;
        AVFormatContext* formatContext;
        AVCodecContext* codecContext;
        AVFrame* decodedFrame;
        AVFrame* resampledFrame;
        SwrContext* resampler;
        int preferredSampleRate { -1 };
        bool disableInvalidPacketDetection { false };
        int rate, channels;
        int streamId;
        int preferredFrameSize;
        double duration;
        bool exhausted{ false };
        bool eof{ false };
};
