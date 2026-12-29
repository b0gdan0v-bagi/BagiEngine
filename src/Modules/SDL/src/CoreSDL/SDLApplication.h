#pragma once

#include <BECore/Application/ApplicationOptions.h>
#include <BECore/Types/Types.h>

namespace BECore {

    struct ApplicationConfig;

    /// The `type` of ApplicationConfig.xml that starts CreateSdlApplication
    inline constexpr StringView kSdlApplicationType = "SDL3ApplicationFabric";

    /// Starts the window, the renderer, the sound and the events of an SDL application and hands them to CoreManager.
    /// What could not start is logged and gives false.
    [[nodiscard]] bool CreateSdlApplication(const ApplicationConfig& config, const ApplicationOptions& options = {});

}  // namespace BECore
