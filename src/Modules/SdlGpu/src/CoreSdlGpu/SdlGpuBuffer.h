#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuBuffer.h>
#include <BECore/Types/Types.h>
#include <CoreSdlGpu/SdlGpuObjects.h>
#include <cstddef>

struct SDL_GPUBuffer;
struct SDL_GPUDevice;

namespace BECore {

    /// A vertex or an index buffer
    class SdlGpuBuffer final : public IGpuBuffer {
    public:
        SdlGpuBuffer(const BufferDesc& desc, SdlGpuObjects& objects, const SdlGpuHandles& handles) : _desc(desc), _handles(objects, handles) {}

        /// As IGpuDevice::CreateBuffer(), on @p device, whose resources @p objects owns
        [[nodiscard]] static IntrusivePtr<SdlGpuBuffer> Create(SDL_GPUDevice& device, SdlGpuObjects& objects, const BufferDesc& desc, Span<const std::byte> initial);

        const BufferDesc& GetDesc() const override {
            return _desc;
        }
        /// Null once the owner is destroyed
        [[nodiscard]] SDL_GPUBuffer* GetSdlBuffer() const {
            return _handles.Get().buffer;
        }
        [[nodiscard]] bool IsOwnedBy(const SdlGpuObjects& objects) const {
            return _handles.IsOwnedBy(objects);
        }

    private:
        BufferDesc _desc;
        SdlGpuOwnedHandles _handles;
    };

}  // namespace BECore
