

#pragma once

#include "constants.h"
#include "IPlugin.h"
#include "IDataStream.h"
#include "IBuffer.h"
#include "IBufferProvider.h"
#include "IDevice.h"

namespace hcnau { namespace core { namespace sdk {

    class IOutput {
        public:
            virtual void Release() = 0;
            virtual void Pause() = 0;
            virtual void Resume() = 0;
            virtual void SetVolume(double volume) = 0;
            virtual double GetVolume() = 0;
            virtual void Stop() = 0;
            virtual OutputState Play(IBuffer *buffer, IBufferProvider *provider) = 0;
            virtual void Drain() = 0;
            virtual double Latency() = 0;
            virtual const char* Name() = 0;
            virtual int GetDefaultSampleRate() = 0;
            virtual IDeviceList* GetDeviceList() = 0;
            virtual bool SetDefaultDevice(const char* deviceId) = 0;
            virtual IDevice* GetDefaultDevice() = 0;
    };

} } }
