#pragma once

#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>

namespace BECore {

    /// A vertex or an index buffer of a device. Its content is set at creation (IGpuDevice::CreateBuffer()). It may be released at any time, also
    /// while a recorded frame reads it: a device keeps what such a frame needs until the GPU is done with it.
    class IGpuBuffer : public RefCounted {
    public:
        ~IGpuBuffer() override = default;

        [[nodiscard]] virtual const BufferDesc& GetDesc() const = 0;
    };

}  // namespace BECore
