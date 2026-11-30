#include "../pch.hpp"
#include "Outputs.h"
#include "../plugins/alsaout/AlsaOut.h"

namespace hcnau { namespace core { namespace audio { namespace outputs {

    struct OutputDeleter {
        void operator()(IOutput* o) { if (o) o->Release(); }
    };

    std::shared_ptr<IOutput> SelectedOutput() {
        static std::shared_ptr<IOutput> instance(new AlsaOut(), OutputDeleter());
        return instance;
    }

} } } }