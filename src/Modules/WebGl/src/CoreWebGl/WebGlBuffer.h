#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuBuffer.h>
#include <CoreWebGl/WebGlObjects.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// A vertex or an index buffer. WebGL fixes which of the two a buffer is at its first bind, and BufferDesc::usage says the same
    class WebGlBuffer final : public IGpuBuffer {
    public:
        WebGlBuffer(const BufferDesc& desc, WebGlObjects& objects, const WebGlHandles& handles) : _desc(desc), _handles(objects, handles) {}

        /// As IGpuDevice::CreateBuffer(), for the backend whose resources @p objects owns. It unbinds the vertex array, which an index
        /// buffer would otherwise be bound into. Empty (logged) for a size of zero or past what GL counts, or more initial data than that
        [[nodiscard]] static IntrusivePtr<WebGlBuffer> Create(WebGlObjects& objects, const BufferDesc& desc, Span<const std::byte> initial);

        const BufferDesc& GetDesc() const override {
            return _desc;
        }
        /// 0 once the owner is destroyed
        [[nodiscard]] uint32_t GetGlBuffer() const {
            return _handles.Get().buffer;
        }
        [[nodiscard]] bool IsOwnedBy(const WebGlObjects& objects) const {
            return _handles.IsOwnedBy(objects);
        }

    private:
        BufferDesc _desc;
        WebGlOwnedHandles _handles;
    };

}  // namespace BECore
