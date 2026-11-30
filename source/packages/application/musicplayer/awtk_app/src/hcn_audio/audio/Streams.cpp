#include "../pch.hpp"
#include "Streams.h"
#include "../plugins/ffmpegdecoder/FfmpegDecoder.h"

static std::string TAG = "Streams";

using namespace hcnau::core::audio;
using namespace hcnau::core::sdk;

using DecoderPtr = std::shared_ptr<IDecoder>;

struct DecoderDeleter {
    void operator()(IDecoder* d) { if (d) d->Release(); }
};

namespace hcnau { namespace core { namespace audio {

    namespace streams {

        IDecoder* GetDecoderForDataStream(IDataStream* dataStream) {
            if (!dataStream) return nullptr;

            IDecoder* decoder = new FfmpegDecoder();

            if (!decoder->Open(dataStream)) {
                hcnau::debug::error(TAG, "FFmpeg could not decode " + std::string(dataStream->Uri()));
                decoder->Release();
                return nullptr;
            }

            hcnau::debug::info(TAG, "opened " + std::string(dataStream->Uri()));
            return decoder;
        }

        DecoderPtr GetDecoderForDataStream(std::shared_ptr<IDataStream> dataStream) {
            auto decoder = GetDecoderForDataStream(dataStream.get());
            return decoder ? DecoderPtr(decoder, DecoderDeleter()) : DecoderPtr();
        }

        std::vector<std::shared_ptr<IDSP>> GetDspPlugins() {
            return {};
        }

    };

} } }