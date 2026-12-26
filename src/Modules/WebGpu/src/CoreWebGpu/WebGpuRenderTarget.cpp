#include "WebGpuRenderTarget.h"

#include <BECore/Logger/LogEvent.h>

namespace BECore {

    IntrusivePtr<WebGpuRenderTarget> WebGpuRenderTarget::Create(WGPUDevice device, uint32_t maxSide, WebGpuResources& resources, uint32_t width, uint32_t height, ColorFormat format) {
        BE_PROFILE_SCOPE("WebGpuRenderTarget::Create");
        if (width == 0 || height == 0 || width > maxSide || height > maxSide) {
            LOG_ERROR("WebGPU: the device makes no render target of {} x {}", width, height);
            return {};
        }
        constexpr WGPUTextureUsage kUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc;
        const WGPUTextureFormat textureFormat = format == ColorFormat::Rgba16Float ? WGPUTextureFormat_RGBA16Float : WGPUTextureFormat_RGBA8UnormSrgb;
        return New<WebGpuRenderTarget>(width, height, format, resources, CreateWebGpuImage(device, textureFormat, width, height, 1, kUsage));
    }

}  // namespace BECore
