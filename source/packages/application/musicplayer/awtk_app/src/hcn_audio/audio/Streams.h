#pragma once

#include "../config.h"
#include "../sdk/IDecoder.h"
#include "../sdk/IDataStream.h"
#include "../sdk/IDSP.h"

#include <memory>
#include <vector>

namespace hcnau { namespace core { namespace audio {

    namespace streams {
        std::shared_ptr<hcnau::core::sdk::IDecoder>
            GetDecoderForDataStream(std::shared_ptr<hcnau::core::sdk::IDataStream> dataStream);

        hcnau::core::sdk::IDecoder*
            GetDecoderForDataStream(hcnau::core::sdk::IDataStream* stream);

        std::vector<std::shared_ptr<hcnau::core::sdk::IDSP>> GetDspPlugins();
    };

} } }