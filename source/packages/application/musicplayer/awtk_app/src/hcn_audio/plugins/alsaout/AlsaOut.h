
#pragma once

#include "pch.h"

#include "../sdk/IOutput.h"
#include "../sdk/IDevice.h"

#include <list>
#include <vector>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <functional>

class AlsaOut : public hcnau::core::sdk::IOutput {
    public:
        AlsaOut();
        virtual ~AlsaOut();

        const char* Name() override { return "AlsaOut"; }

        void Release() override;
        void Pause() override ;
        void Resume() override;
        void SetVolume(double volume) override;
        double GetVolume() override;
        void Stop() override;
        double Latency() override;
        void Drain() override;

        hcnau::core::sdk::OutputState Play(
            hcnau::core::sdk::IBuffer *buffer,
            hcnau::core::sdk::IBufferProvider *provider) override;

        hcnau::core::sdk::IDeviceList* GetDeviceList() override;
        bool SetDefaultDevice(const char* deviceId) override;
        hcnau::core::sdk::IDevice* GetDefaultDevice() override;
        int GetDefaultSampleRate() override { return -1; }

    private:
        struct BufferContext {
            hcnau::core::sdk::IBuffer *buffer;
            hcnau::core::sdk::IBufferProvider *provider;
        };

        size_t CountBuffersWithProvider(hcnau::core::sdk::IBufferProvider* provider);
        void SetFormat(hcnau::core::sdk::IBuffer *buffer);
        void InitDevice();
        void CloseDevice();
        void WriteLoop();
        std::string GetPreferredDeviceId();

        std::string device;
        snd_pcm_t* pcmHandle;
        snd_pcm_hw_params_t* hardware;
        snd_pcm_format_t pcmFormat;
        snd_pcm_access_t pcmType;

        size_t channels;
        size_t rate;
        double volume;
        double latency;
        volatile bool quit, paused, initialized;

        std::unique_ptr<std::thread> writeThread;
        std::recursive_mutex stateMutex;
        std::condition_variable_any threadEvent;
        std::mutex mutex;

        std::list<std::shared_ptr<BufferContext>> buffers;
};
