#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/GpuOwned.h>
#include <CoreWebGpu/WebGpuResources.h>
#include <cstdint>

namespace BECore {

    /// A colour texture that is drawn into: sRGB for ColorFormat::Output, RGBA16Float for ColorFormat::Rgba16Float. It is opaque black from
    /// the backend that made it until something writes it, which IsWritten() says. It may be held past the backend, which takes its GPU texture
    class WebGpuRenderTarget final : public GpuRenderTargetBase {
    public:
        WebGpuRenderTarget(uint32_t width, uint32_t height, ColorFormat format, WebGpuResources& resources, WebGpuImage image)
            : GpuRenderTargetBase(width, height, format), _image(resources, std::move(image)) {}

        /// As IRenderer::CreateRenderTarget() for ColorFormat::Output and CreateColorTarget() for another @p format, for the backend whose
        /// resources @p resources owns and whose device takes sides up to @p maxSide. Empty (logged) when a side is zero or too long
        [[nodiscard]] static IntrusivePtr<WebGpuRenderTarget> Create(WGPUDevice device, uint32_t maxSide, WebGpuResources& resources, uint32_t width, uint32_t height,
                                                                     ColorFormat format = ColorFormat::Output);

        /// The view of the texture; null once the owner is destroyed, and for a float target, which the other backends' ImGui does not show
        void* GetImGuiTextureId() const override {
            return GetColorFormat() == ColorFormat::Output ? GetView() : nullptr;
        }
        /// Null once the owner is destroyed
        [[nodiscard]] WGPUTexture GetTexture() const {
            return _image.GetTexture();
        }
        /// Null once the owner is destroyed
        [[nodiscard]] WGPUTextureView GetView() const {
            return _image.GetView();
        }
        [[nodiscard]] bool IsOwnedBy(const WebGpuResources& resources) const {
            return _image.IsOwnedBy(resources);
        }
        /// Of the image the view is of (WebGpuImage::serial)
        [[nodiscard]] uint64_t GetImageSerial() const {
            return _image.GetSerial();
        }

    private:
        WebGpuOwnedImage _image;
    };

}  // namespace BECore
