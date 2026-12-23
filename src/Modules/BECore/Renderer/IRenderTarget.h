#pragma once

#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <cstdint>

namespace BECore {

    // Offscreen render target whose result is shown as an ImGui image, or sampled by a later pass (IGpuDevice::SetTargetTexture()). Obtained from
    // IRenderer::CreateRenderTarget() or CreateColorTarget().
    class IRenderTarget : public RefCounted {
    public:
        IRenderTarget() = default;
        ~IRenderTarget() override = default;

        virtual uint32_t GetWidth() const = 0;
        virtual uint32_t GetHeight() const = 0;

        // The format a pipeline drawn into this target must have been made with (PipelineDesc::colorFormat)
        virtual ColorFormat GetColorFormat() const = 0;

        // The native handle as an ImTextureID: a VkDescriptorSet (ImGui_ImplVulkan_AddTexture()) on Vulkan, an SDL_Texture* on SDL, an
        // SDL_GPUTexture* on SDL GPU, the GL name on WebGL, a WGPUTextureView on WebGPU
        virtual void* GetImGuiTextureId() const = 0;
    };

}  // namespace BECore
