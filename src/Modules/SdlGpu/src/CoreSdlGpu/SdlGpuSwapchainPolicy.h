#pragma once

#include <SDL3/SDL_gpu.h>

namespace BECore::SdlGpuSwapchainPolicy {

    /// An sRGB swapchain: what is written into it from linear colours, or copied from the sRGB back buffer, comes out as it was meant
    inline constexpr SDL_GPUSwapchainComposition kComposition = SDL_GPU_SWAPCHAINCOMPOSITION_SDR_LINEAR;

    /// The present mode of a window's swapchain, chosen as the Vulkan backend does (VulkanSwapchainPolicy::ChoosePresentMode); every window
    /// has VSYNC. @p uncapped is what a benchmark asks for: not to wait for the display
    [[nodiscard]] constexpr SDL_GPUPresentMode ChoosePresentMode(bool offersImmediate, bool offersMailbox, bool uncapped) {
        if (!uncapped) {
            return SDL_GPU_PRESENTMODE_VSYNC;
        }
        if (offersImmediate) {
            return SDL_GPU_PRESENTMODE_IMMEDIATE;
        }
        return offersMailbox ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC;
    }

}  // namespace BECore::SdlGpuSwapchainPolicy
