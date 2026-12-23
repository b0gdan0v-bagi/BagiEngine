#include "WebGpuBuffer.h"

#include <BECore/Logger/LogEvent.h>

namespace BECore {

    IntrusivePtr<WebGpuBuffer> WebGpuBuffer::Create(WGPUDevice device, uint64_t deviceId, uint64_t maxBytes, const BufferDesc& desc, Span<const std::byte> initial) {
        BE_PROFILE_SCOPE("WebGpuBuffer::Create");
        // The API takes a mapped buffer of a multiple of 4 bytes alone, so an odd count of 16-bit indices is padded
        const uint64_t size = (uint64_t{desc.size} + 3) / 4 * 4;
        if (desc.size == 0 || size > maxBytes || initial.size() > desc.size) {
            LOG_ERROR("WebGPU: no buffer '{}' of {} bytes with {} initial ones", desc.debugName.ToStringView(), desc.size, initial.size());
            return {};
        }
        WGPUBufferDescriptor descriptor = WGPU_BUFFER_DESCRIPTOR_INIT;
        descriptor.usage = (desc.usage == BufferUsage::Vertex ? WGPUBufferUsage_Vertex : WGPUBufferUsage_Index) | WGPUBufferUsage_CopyDst;
        descriptor.size = size;
        descriptor.mappedAtCreation = 1;  // zeros past the initial bytes
        WebGpuBufferPtr buffer(wgpuDeviceCreateBuffer(device, &descriptor));
        void* const mapped = wgpuBufferGetMappedRange(buffer.get(), 0, static_cast<size_t>(size));
        if (!mapped) {
            LOG_ERROR("WebGPU: the buffer '{}' of {} bytes cannot be filled", desc.debugName.ToStringView(), desc.size);
            return {};
        }
        std::copy(initial.begin(), initial.end(), static_cast<std::byte*>(mapped));
        wgpuBufferUnmap(buffer.get());
        return New<WebGpuBuffer>(desc, deviceId, std::move(buffer));
    }

}  // namespace BECore
