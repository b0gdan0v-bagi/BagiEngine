#pragma once

#include <BECore/Renderer/Gpu/IGpuDepthTexture.h>
#include <CoreWebGpu/WebGpuResources.h>
#include <cstdint>

namespace BECore {

    /// A Depth32Float attachment of a WebGpuDevice. It may be held past the backend, which takes its GPU texture
    class WebGpuDepthTexture final : public IGpuDepthTexture {
    public:
        WebGpuDepthTexture(uint32_t width, uint32_t height, WebGpuResources& resources, WebGpuImage image) : _width(width), _height(height), _image(resources, std::move(image)) {}

        uint32_t GetWidth() const override {
            return _width;
        }
        uint32_t GetHeight() const override {
            return _height;
        }
        DepthFormat GetFormat() const override {
            return DepthFormat::Depth32Float;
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
        /// An earlier pass has given it content, which a later one may load and a draw may sample
        [[nodiscard]] bool IsWritten() const {
            return _written;
        }
        void MarkWritten() {
            _written = true;
        }

    private:
        uint32_t _width = 0;
        uint32_t _height = 0;
        bool _written = false;
        WebGpuOwnedImage _image;
    };

}  // namespace BECore
