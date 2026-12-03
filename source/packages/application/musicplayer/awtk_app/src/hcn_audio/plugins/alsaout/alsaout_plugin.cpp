

#include "pch.h"

#include "../sdk/constants.h"
#include "../sdk/IPlugin.h"
#include "../sdk/IOutput.h"

#include "AlsaOut.h"

class AlsaPlugin : public hcnau::core::sdk::IPlugin {
    public:
        void Release() override { delete this; }
        const char* Name() override { return "AlsaOut IOutput"; }
        const char* Version() override { return HCN_AUDIO_VERSION_WITH_COMMIT_HASH; }
        const char* Author() override { return "Julian Cromarty, clangen"; }
        const char* Guid() override { return "668a75e6-1816-4c75-a361-a9d48906f23f"; }
        bool Configurable() override { return false; }
        void Configure() override { }
        void Reload() override { }
        int SdkVersion() override { return hcnau::core::sdk::SdkVersion; }
};

extern "C" hcnau::core::sdk::IPlugin* GetPlugin() {
	return new AlsaPlugin();
}

extern "C" hcnau::core::sdk::IOutput* GetAudioOutput() {
	return new AlsaOut();
}
