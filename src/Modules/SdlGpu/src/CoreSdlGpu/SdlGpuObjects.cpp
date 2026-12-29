#include "SdlGpuObjects.h"

#include <SDL3/SDL_gpu.h>

namespace BECore {

    void SdlGpuHandles::Release(SDL_GPUDevice& device) {
        if (buffer) {
            SDL_ReleaseGPUBuffer(&device, buffer);
        }
        if (texture) {
            SDL_ReleaseGPUTexture(&device, texture);
        }
        if (pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(&device, pipeline);
        }
        *this = {};
    }

    SdlGpuObjects::~SdlGpuObjects() {
        Destroy();
    }

    void SdlGpuObjects::Initialize(SDL_GPUDevice& device) {
        ASSERT(_device == nullptr);
        _device = &device;
    }

    void SdlGpuObjects::Destroy() {
        _owners.ReleaseAll([this](SdlGpuHandles& handles) { handles.Release(*_device); });
        _device = nullptr;
    }

    void SdlGpuObjects::Adopt(SdlGpuOwnedHandles& owned) {
        ASSERT(_device != nullptr);
        _owners.Add(owned);
    }

    void SdlGpuObjects::Release(SdlGpuOwnedHandles& owned) {
        _owners.Release(owned, [this](SdlGpuHandles& handles) { handles.Release(*_device); });
    }

}  // namespace BECore
