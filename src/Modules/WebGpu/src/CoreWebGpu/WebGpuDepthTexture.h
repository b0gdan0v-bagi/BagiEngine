#pragma once

#include <BECore/Renderer/Gpu/GpuOwned.h>
#include <CoreWebGpu/WebGpuResources.h>
#include <cstdint>

namespace BECore {

    /// A Depth32Float attachment of a WebGpuDevice. Once an earlier pass has written it, a later one may load it and a draw may sample it. It may
    /// be held past the backend, which takes its GPU texture
    class WebGpuDepthTexture final : public GpuDepthTextureBase {
    public:
        WebGpuDepthTexture(uint32_t width, uint32_t height, WebGpuResources& resources, WebGpuImage image) : GpuDepthTextureBase(width, height), _image(resources, std::move(image)) {}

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
