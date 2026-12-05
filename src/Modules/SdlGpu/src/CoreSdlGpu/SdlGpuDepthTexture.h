#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDepthTexture.h>
#include <CoreSdlGpu/SdlGpuObjects.h>
#include <cstdint>

struct SDL_GPUDevice;
struct SDL_GPUTexture;

namespace BECore {

    /// A depth attachment that later passes sample. Its content is undefined until a pass has written it, which IsWritten() says
    class SdlGpuDepthTexture final : public IGpuDepthTexture {
    public:
        SdlGpuDepthTexture(uint32_t width, uint32_t height, SdlGpuObjects& objects, const SdlGpuHandles& handles) : _width(width), _height(height), _handles(objects, handles) {}

        /// As IGpuDevice::CreateDepthTexture(), on @p device, whose resources @p objects owns
        [[nodiscard]] static IntrusivePtr<SdlGpuDepthTexture> Create(SDL_GPUDevice& device, SdlGpuObjects& objects, uint32_t width, uint32_t height);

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
        DepthFormat GetFormat() const override {
            return DepthFormat::Depth32Float;
        }
        /// Null once the owner is destroyed
        [[nodiscard]] SDL_GPUTexture* GetSdlTexture() const {
            return _handles.Get().texture;
        }
        [[nodiscard]] bool IsOwnedBy(const SdlGpuObjects& objects) const {
            return _handles.IsOwnedBy(objects);
        }

    private:
        uint32_t _width = 0;
        uint32_t _height = 0;
        bool _written = false;
        SdlGpuOwnedHandles _handles;
    };

}  // namespace BECore
