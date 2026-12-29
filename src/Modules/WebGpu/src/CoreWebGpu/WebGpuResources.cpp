#include "WebGpuResources.h"

namespace BECore {

    WebGpuImage CreateWebGpuImage(WGPUDevice device, WGPUTextureFormat format, uint32_t width, uint32_t height, uint32_t levels, WGPUTextureUsage usage) {
        WGPUTextureDescriptor descriptor = WGPU_TEXTURE_DESCRIPTOR_INIT;
        descriptor.usage = usage;
        descriptor.size = {width, height, 1};
        descriptor.format = format;
        descriptor.mipLevelCount = levels;
        WebGpuImage image;
        image.texture.reset(wgpuDeviceCreateTexture(device, &descriptor));
        image.view.reset(wgpuTextureCreateView(image.texture.get(), nullptr));
        static uint64_t lastSerial = 0;  // main thread only
        image.serial = ++lastSerial;
        return image;
    }

    WebGpuResources::~WebGpuResources() {
        Destroy();
    }

    void WebGpuResources::Destroy() {
        // Emptying an image releases it
        _owners.ReleaseAll([](WebGpuImage&) {});
        EndRecording();
    }

    uint64_t WebGpuResources::FindSerial(WGPUTextureView view) const {
        const Owned* found = _owners.FindIf([view](const WebGpuImage& image) { return image.view.get() == view; });
        return found != nullptr ? found->Get().serial : 0;
    }

    void WebGpuResources::Adopt(Owned& owned) {
        _owners.Add(owned);
    }

    void WebGpuResources::Release(Owned& owned) {
        _owners.Release(owned, [this](WebGpuImage& image) {
            image.view.reset();
            if (_recording && image.texture) {
                _retired.push_back(std::move(image.texture));
            }
        });
    }

}  // namespace BECore
