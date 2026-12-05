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

    SdlGpuOwnedHandles::SdlGpuOwnedHandles(SdlGpuObjects& objects, const SdlGpuHandles& handles) : _objects(&objects), _handles(handles) {
        objects.Adopt(*this);
    }

    SdlGpuOwnedHandles::~SdlGpuOwnedHandles() {
        if (_objects) {
            _objects->Release(*this);
        }
    }

    SdlGpuObjects::~SdlGpuObjects() {
        Destroy();
    }

    void SdlGpuObjects::Initialize(SDL_GPUDevice& device) {
        ASSERT(_device == nullptr);
        _device = &device;
    }

    void SdlGpuObjects::Destroy() {
        for (SdlGpuOwnedHandles* owner : _owners) {
            owner->_handles.Release(*_device);
            owner->_objects = nullptr;
        }
        _owners.clear();
        _device = nullptr;
    }

    void SdlGpuObjects::Adopt(SdlGpuOwnedHandles& owner) {
        ASSERT(_device != nullptr);
        _owners.push_back(&owner);
    }

    void SdlGpuObjects::Release(SdlGpuOwnedHandles& owner) {
        owner._handles.Release(*_device);
        owner._objects = nullptr;
        const auto found = std::find(_owners.begin(), _owners.end(), &owner);
        if (found != _owners.end()) {
            _owners.erase_unsorted(found);
        }
    }

}  // namespace BECore
