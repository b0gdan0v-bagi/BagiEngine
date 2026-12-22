#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// Why the page has no WebGPU device (web/webgpu_device.js asks the browser before main()); empty when it has one
    [[nodiscard]] String GetWebGpuPageDeviceReason();

    /// The errors the page's device reported that no error scope took, since the page started
    [[nodiscard]] int GetWebGpuPageErrorCount();

}  // namespace BECore
