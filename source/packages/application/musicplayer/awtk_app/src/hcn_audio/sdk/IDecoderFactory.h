
#pragma once

#include "IDecoder.h"

namespace hcnau { namespace core { namespace sdk {

    class  IDecoderFactory{
        public:
            virtual IDecoder* CreateDecoder() = 0;
            virtual void Release() = 0;
            virtual bool CanHandle(const char* type) const = 0;
    };

} } }
