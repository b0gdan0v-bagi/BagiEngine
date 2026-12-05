#pragma once

#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// The SDL GPU driver a backend runs on
    CORE_ENUM(SdlGpuDriver, uint8_t, Metal, Vulkan)

}  // namespace BECore
