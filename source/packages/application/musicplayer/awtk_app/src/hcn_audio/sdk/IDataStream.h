

#pragma once

#include "constants.h"

namespace hcnau { namespace core { namespace sdk {

    typedef long PositionType;

    class IDataStream {
        public:
            virtual ~IDataStream() {}
            virtual bool Open(const char *uri, OpenFlags flags) = 0;
            virtual bool Close() = 0;
            virtual void Interrupt() = 0;
            virtual void Release() = 0;
            virtual bool Readable() = 0;
            virtual bool Writable() = 0;
            virtual PositionType Read(void *buffer, PositionType readBytes) = 0;
            virtual PositionType Write(void *buffer, PositionType writeBytes) = 0;
            virtual bool SetPosition(PositionType position) = 0;
            virtual PositionType Position() = 0;
            virtual bool Seekable() = 0;
            virtual bool Eof() = 0;
            virtual long Length() = 0;
            virtual const char* Type() = 0;
            virtual const char* Uri() = 0;
            virtual bool CanPrefetch() = 0;
    };

} } }