#pragma once

#include <BECore/Application/IApplicationFabric.h>

namespace BECore {

    class [[deprecated("use CreateSdlApplication")]] SDL3ApplicationFabric : public IApplicationFabric {
        BE_CLASS(SDL3ApplicationFabric)
    public:
        bool Create(const ApplicationConfig& config, const ApplicationOptions& options) override;
    };

}  // namespace BECore
