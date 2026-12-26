#pragma once

#include <BECore/Types/Types.h>
#include <webgpu/webgpu.h>

namespace BECore {

    /// The device web/webgpu_device.js got from the browser before main(), with @p instance as the parent of its asynchronous answers;
    /// null when the page has none or the browser took it. The caller releases it; the page's device itself lives on
    [[nodiscard]] WGPUDevice ImportWebGpuPageDevice(WGPUInstance instance);

    /// Why the page has no device; empty when it has one
    [[nodiscard]] String GetWebGpuPageDeviceReason();

    /// The browser took the page's device. A read of a flag of the page, cheap enough for every frame
    [[nodiscard]] bool IsWebGpuPageDeviceLost();

    /// Has the page tell its user that the graphics context is gone, through Module.bagiGraphicsLost of web/shell.html; nothing on a page
    /// without that function
    void TellWebGpuPageOfTheLoss();

    /// The errors the page's device reported that no error scope took, since the page started
    [[nodiscard]] int GetWebGpuPageErrorCount();

}  // namespace BECore
