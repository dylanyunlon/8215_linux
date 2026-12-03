

#pragma once

#include "IBuffer.h"

namespace hcnau { namespace core { namespace sdk {

    class IBufferProvider {
        public:
            virtual void OnBufferProcessed(IBuffer *buffer) = 0;
    };

} } }
