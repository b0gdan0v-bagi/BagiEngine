#include "SdlGpuDepthTexture.h"

#include <BECore/Logger/LogEvent.h>
#include <CoreSdlGpu/SdlGpuFormats.h>

namespace BECore {

    IntrusivePtr<SdlGpuDepthTexture> SdlGpuDepthTexture::Create(SDL_GPUDevice& device, SdlGpuObjects& objects, uint32_t width, uint32_t height) {
        BE_PROFILE_SCOPE("SdlGpuDepthTexture::Create");
        constexpr SDL_GPUTextureUsageFlags kUsage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        if (width == 0 || height == 0 || width > kSdlGpuMaxTextureSide || height > kSdlGpuMaxTextureSide ||
            !SDL_GPUTextureSupportsFormat(&device, kSdlGpuDepthFormat, SDL_GPU_TEXTURETYPE_2D, kUsage)) {
            LOG_ERROR("SDL GPU: the device makes no depth texture of {} x {}", width, height);
            return {};
        }
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = kSdlGpuDepthFormat;
        info.usage = kUsage;
        info.width = width;
        info.height = height;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SdlGpuHandles handles;
        handles.texture = SDL_CreateGPUTexture(&device, &info);
        if (!handles.texture) {
            LOG_ERROR("SDL GPU: a depth texture of {} x {} could not be made: {}", width, height, SDL_GetError());
            return {};
        }
        return New<SdlGpuDepthTexture>(width, height, objects, handles);
    }

}  // namespace BECore
