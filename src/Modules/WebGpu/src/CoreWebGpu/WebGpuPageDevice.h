#pragma once

#include <BECore/Types/Types.h>
#include <webgpu/webgpu.h>

namespace BECore {

    /// The device web/webgpu_device.js got from the browser before main(), with @p instance as the parent of its asynchronous answers;
    /// null when the page has none. The caller releases it; the page's device itself lives on
    [[nodiscard]] WGPUDevice ImportWebGpuPageDevice(WGPUInstance instance);

    /// Why the page has no device; empty when it has one
    [[nodiscard]] String GetWebGpuPageDeviceReason();

    /// The errors the page's device reported that no error scope took, since the page started
    [[nodiscard]] int GetWebGpuPageErrorCount();

}  // namespace BECore
