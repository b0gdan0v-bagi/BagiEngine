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

    WebGpuOwnedImage::WebGpuOwnedImage(WebGpuResources& resources, WebGpuImage image) : _resources(&resources), _image(std::move(image)) {
        resources._owners.push_back(this);
    }

    WebGpuOwnedImage::~WebGpuOwnedImage() {
        if (_resources) {
            _resources->Release(*this);
        }
    }

    WebGpuResources::~WebGpuResources() {
        Destroy();
    }

    void WebGpuResources::Destroy() {
        for (WebGpuOwnedImage* owner : _owners) {
            owner->_image = {};
            owner->_resources = nullptr;
        }
        _owners.clear();
        EndRecording();
    }

    uint64_t WebGpuResources::FindSerial(WGPUTextureView view) const {
        const auto found = std::find_if(_owners.begin(), _owners.end(), [view](const WebGpuOwnedImage* owner) { return owner->GetView() == view; });
        return found != _owners.end() ? (*found)->GetSerial() : 0;
    }

    void WebGpuResources::Release(WebGpuOwnedImage& owner) {
        owner._image.view.reset();
        if (_recording && owner._image.texture) {
            _retired.push_back(std::move(owner._image.texture));
        }
        owner._image = {};
        owner._resources = nullptr;
        const auto found = std::find(_owners.begin(), _owners.end(), &owner);
        if (found != _owners.end()) {
            _owners.erase_unsorted(found);
        }
    }

}  // namespace BECore
