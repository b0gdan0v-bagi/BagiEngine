#pragma once

#include <CoreSdlGpu/SdlGpuDriver.h>
#include <SDL3/SDL_gpu.h>

namespace BECore {

    /// A pipeline for ImGui_ImplSDLGPU3_RenderDrawData() into an sRGB target of @p format: the upstream one, blending as it does, with the
    /// vertex colours made linear (config/shaders/ImGui.slang). Null when SDL refuses it (SDL_GetError()). The caller releases it
    [[nodiscard]] SDL_GPUGraphicsPipeline* CreateSdlGpuImGuiPipeline(SDL_GPUDevice& device, SdlGpuDriver driver, SDL_GPUTextureFormat format);

}  // namespace BECore
