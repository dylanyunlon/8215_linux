

#pragma once

#include "IDataStream.h"
#include "IBuffer.h"

namespace hcnau { namespace core { namespace sdk {

    class IDecoder {
        public:
            virtual void Release() = 0;
            virtual double SetPosition(double seconds) = 0;
            virtual bool GetBuffer(IBuffer *buffer) = 0;
            virtual double GetDuration() = 0;
            virtual bool Open(IDataStream *stream) = 0;
            virtual bool Exhausted() = 0;
            virtual void SetPreferredSampleRate(int rate) = 0;
    };

} } }
