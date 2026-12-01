

#pragma once

#include "IBuffer.h"

namespace hcnau { namespace core { namespace sdk {

    class IDSP {
        public:
            virtual void Release() = 0;
            virtual bool Process(IBuffer* buffer) = 0;
    };

} } }
