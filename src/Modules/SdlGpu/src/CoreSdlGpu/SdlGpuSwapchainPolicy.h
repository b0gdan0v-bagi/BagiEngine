#pragma once

#include <SDL3/SDL_gpu.h>

namespace BECore::SdlGpuSwapchainPolicy {

    /// The present mode of a window's swapchain, chosen as the Vulkan backend does (VulkanSwapchainPolicy::ChoosePresentMode); every window
    /// has VSYNC. @p uncapped is what a benchmark asks for: not to wait for the display
    [[nodiscard]] constexpr SDL_GPUPresentMode ChoosePresentMode(bool offersImmediate, bool offersMailbox, bool uncapped) {
        if (uncapped && offersImmediate) {
            return SDL_GPU_PRESENTMODE_IMMEDIATE;
        }
        return offersMailbox ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC;
    }

}  // namespace BECore::SdlGpuSwapchainPolicy
