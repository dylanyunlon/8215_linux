

#pragma once

#include <string>
#include <string.h>

namespace hcnau { namespace core { namespace sdk {

    class IDevice {
        public:
            virtual void Release() = 0;
            virtual const char* Name() const = 0;
            virtual const char* Id() const = 0;
    };

    class IDeviceList {
        public:
            virtual void Release() = 0;
            virtual size_t Count() const = 0;
            virtual const IDevice* At(size_t index) const = 0;
    };

    template <typename Device, typename Output>
    IDevice* findDeviceById(Output* output, const std::string& deviceId) {
        IDevice* result = nullptr;
        auto deviceList = output->GetDeviceList();
        if (deviceList) {
            for (size_t i = 0; i < deviceList->Count(); i++) {
                auto device = deviceList->At(i);
                if (device->Id() == deviceId) {
                    return new Device(device->Id(), device->Name());
                }
            }
            deviceList->Release();
        }
        return result;
    }

    template <typename Prefs, typename Device, typename Output>
    bool setDefaultDevice(Prefs* prefs, Output* output, const char* key, const char* deviceId) {
        if (!prefs || !deviceId || !strlen(deviceId)) {
            prefs->SetString(key, "");
            return true;
        }

        auto device = findDeviceById<Device, Output>(output, deviceId);
        if (device) {
            device->Release();
            prefs->SetString(key, deviceId);
            return true;
        }

        return false;
    }

} } }
