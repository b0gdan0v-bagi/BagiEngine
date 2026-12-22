#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuBuffer.h>
#include <BECore/Types/Types.h>
#include <CoreWebGpu/WebGpuObjects.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// A vertex or an index buffer of a WebGpuDevice. Releasing it destroys nothing: commands recorded with it keep it until they are done
    class WebGpuBuffer final : public IGpuBuffer {
    public:
        WebGpuBuffer(const BufferDesc& desc, uint64_t deviceId, WebGpuBufferPtr buffer) : _desc(desc), _deviceId(deviceId), _buffer(std::move(buffer)) {}

        /// As IGpuDevice::CreateBuffer() of the device @p deviceId: empty (logged) for a size of zero or past @p maxBytes and for more initial
        /// bytes than the size
        [[nodiscard]] static IntrusivePtr<WebGpuBuffer> Create(WGPUDevice device, uint64_t deviceId, uint64_t maxBytes, const BufferDesc& desc, Span<const std::byte> initial);

        const BufferDesc& GetDesc() const override {
            return _desc;
        }
        [[nodiscard]] WGPUBuffer GetHandle() const {
            return _buffer.get();
        }
        [[nodiscard]] bool IsOwnedBy(uint64_t deviceId) const {
            return _deviceId == deviceId;
        }

    private:
        BufferDesc _desc;
        uint64_t _deviceId = 0;
        WebGpuBufferPtr _buffer;
    };

}  // namespace BECore
