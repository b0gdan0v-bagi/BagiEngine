#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <CoreWebGpu/WebGpuResources.h>
#include <cstdint>

namespace BECore {

    /// A colour texture that is drawn into: sRGB for ColorFormat::Output, RGBA16Float for ColorFormat::Rgba16Float. Its content is undefined
    /// until something has written it, which IsWritten() says. It may be held past the backend, which takes its GPU texture
    class WebGpuRenderTarget final : public IRenderTarget {
    public:
        WebGpuRenderTarget(uint32_t width, uint32_t height, ColorFormat format, WebGpuResources& resources, WebGpuImage image)
            : _width(width), _height(height), _colorFormat(format), _image(resources, std::move(image)) {}

        /// As IRenderer::CreateRenderTarget() for ColorFormat::Output and CreateColorTarget() for another @p format, for the backend whose
        /// resources @p resources owns and whose device takes sides up to @p maxSide. Empty (logged) when a side is zero or too long
        [[nodiscard]] static IntrusivePtr<WebGpuRenderTarget> Create(WGPUDevice device, uint32_t maxSide, WebGpuResources& resources, uint32_t width, uint32_t height,
                                                                     ColorFormat format = ColorFormat::Output);

        [[nodiscard]] bool IsWritten() const {
            return _written;
        }
        void MarkWritten() {
            _written = true;
        }

        uint32_t GetWidth() const override {
            return _width;
        }
        uint32_t GetHeight() const override {
            return _height;
        }
        ColorFormat GetColorFormat() const override {
            return _colorFormat;
        }
        /// The view of the texture; null once the owner is destroyed, and for a float target, which the other backends' ImGui does not show
        void* GetImGuiTextureId() const override {
            return _colorFormat == ColorFormat::Output ? GetView() : nullptr;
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
        uint32_t _width = 0;
        uint32_t _height = 0;
        ColorFormat _colorFormat = ColorFormat::Output;
        bool _written = false;
        WebGpuOwnedImage _image;
    };

}  // namespace BECore
