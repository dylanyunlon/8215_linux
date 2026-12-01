

#pragma once

#include "IDataStream.h"

namespace hcnau { namespace core { namespace sdk {
    class IDataStreamFactory{
        public:
            using OpenFlags = hcnau::core::sdk::OpenFlags;

            virtual bool CanRead(const char *uri) = 0;
            virtual IDataStream* Open(const char *uri, OpenFlags flags) = 0;
            virtual void Release() = 0;
    };

} } }
