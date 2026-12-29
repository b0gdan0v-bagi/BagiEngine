#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/GpuOwned.h>
#include <CoreSdlGpu/SdlGpuObjects.h>
#include <cstdint>

struct SDL_GPUDevice;
struct SDL_GPUTexture;

namespace BECore {

    /// A colour attachment of its own, in kSdlGpuColorFormat or, for ColorFormat::Rgba16Float, kSdlGpuFloatColorFormat. It is opaque black until
    /// something writes it, which IsWritten() says; a load or a capture of an unwritten target counts it as empty. It may be held past the
    /// backend, which takes its SDL texture
    class SdlGpuRenderTarget final : public GpuRenderTargetBase {
    public:
        SdlGpuRenderTarget(uint32_t width, uint32_t height, ColorFormat format, SdlGpuObjects& objects, const SdlGpuHandles& handles)
            : GpuRenderTargetBase(width, height, format), _handles(objects, handles) {}

        /// As IRenderer::CreateRenderTarget() for ColorFormat::Output and CreateColorTarget() for another @p format, on @p device, whose
        /// resources @p objects owns. Empty (logged) when a side is zero or too long, or SDL fails; the caller has asked the device whether
        /// it makes @p format, which SDL would end the process over
        [[nodiscard]] static IntrusivePtr<SdlGpuRenderTarget> Create(SDL_GPUDevice& device, SdlGpuObjects& objects, uint32_t width, uint32_t height, ColorFormat format = ColorFormat::Output);

        /// The SDL_GPUTexture*, which is what imgui_impl_sdlgpu3 takes; null once the owner is destroyed, and for a float target, which ImGui's
        /// pipeline does not show
        void* GetImGuiTextureId() const override {
            return GetColorFormat() == ColorFormat::Output ? GetSdlTexture() : nullptr;
        }
        /// Null once the owner is destroyed
        [[nodiscard]] SDL_GPUTexture* GetSdlTexture() const {
            return _handles.Get().texture;
        }
        [[nodiscard]] bool IsOwnedBy(const SdlGpuObjects& objects) const {
            return _handles.IsOwnedBy(objects);
        }

    private:
        SdlGpuOwnedHandles _handles;
    };

}  // namespace BECore
