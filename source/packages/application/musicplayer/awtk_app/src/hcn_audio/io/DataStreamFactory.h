/* DataStreamFactory.h — simplified for embedded (no plugin discovery) */
#pragma once

#include "../config.h"
#include "../sdk/IDataStream.h"
#include <memory>

namespace hcnau { namespace core { namespace io {

    class DataStreamFactory {
        public:
            using DataStreamPtr = std::shared_ptr<hcnau::core::sdk::IDataStream>;
            using OpenFlags = hcnau::core::sdk::OpenFlags;

            static DataStreamPtr OpenSharedDataStream(const char* uri, OpenFlags flags);

        private:
            DataStreamFactory() = default;
    };

} } }