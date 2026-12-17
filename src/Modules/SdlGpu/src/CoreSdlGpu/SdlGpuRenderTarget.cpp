#include "SdlGpuRenderTarget.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreSdlGpu/SdlGpuFormats.h>

namespace BECore {

    IntrusivePtr<SdlGpuRenderTarget> SdlGpuRenderTarget::Create(SDL_GPUDevice& device, SdlGpuObjects& objects, uint32_t width, uint32_t height, ColorFormat format) {
        BE_PROFILE_SCOPE("SdlGpuRenderTarget::Create");
        if (width == 0 || height == 0 || width > kSdlGpuMaxTextureSide || height > kSdlGpuMaxTextureSide) {
            LOG_ERROR("SDL GPU: the device makes no render target of {} x {}", width, height);
            return {};
        }
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = ToSdlGpuColorFormat(format);
        // Sampled by ImGui::Image, and by a later pass of the device (SetTargetTexture())
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = width;
        info.height = height;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SdlGpuHandles handles;
        handles.texture = SDL_CreateGPUTexture(&device, &info);
        if (!handles.texture) {
            LOG_ERROR("SDL GPU: a render target of {} x {} could not be made: {}", width, height, SDL_GetError());
            return {};
        }
        return New<SdlGpuRenderTarget>(width, height, format, objects, handles);
    }

}  // namespace BECore
