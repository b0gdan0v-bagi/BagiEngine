#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/GpuOwned.h>
#include <CoreSdlGpu/SdlGpuObjects.h>
#include <cstdint>

struct SDL_GPUDevice;
struct SDL_GPUTexture;

namespace BECore {

    /// A depth attachment that later passes sample. Its content is undefined until a pass has written it, which IsWritten() says
    class SdlGpuDepthTexture final : public GpuDepthTextureBase {
    public:
        SdlGpuDepthTexture(uint32_t width, uint32_t height, SdlGpuObjects& objects, const SdlGpuHandles& handles) : GpuDepthTextureBase(width, height), _handles(objects, handles) {}

        /// As IGpuDevice::CreateDepthTexture(), on @p device, whose resources @p objects owns
        [[nodiscard]] static IntrusivePtr<SdlGpuDepthTexture> Create(SDL_GPUDevice& device, SdlGpuObjects& objects, uint32_t width, uint32_t height);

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
