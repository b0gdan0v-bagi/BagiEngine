#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/GpuOwned.h>
#include <CoreWebGl/WebGlObjects.h>
#include <cstdint>

namespace BECore {

    /// A 32-bit float depth texture, sampled nearest and without a comparison. It is written, as IsWritten() says, once a pass has had it as its
    /// depth attachment
    class WebGlDepthTexture final : public GpuDepthTextureBase {
    public:
        WebGlDepthTexture(uint32_t width, uint32_t height, WebGlObjects& objects, const WebGlHandles& handles) : GpuDepthTextureBase(width, height), _handles(objects, handles) {}

        /// As IGpuDevice::CreateDepthTexture(), for the backend whose resources @p objects owns and whose context takes sides up to
        /// @p maxSide. Empty (logged) when a side is zero or too long, or the context makes none
        [[nodiscard]] static IntrusivePtr<WebGlDepthTexture> Create(WebGlObjects& objects, uint32_t maxSide, uint32_t width, uint32_t height);

        /// 0 once the owner is destroyed
        [[nodiscard]] uint32_t GetGlTexture() const {
            return _handles.Get().texture;
        }
        [[nodiscard]] bool IsOwnedBy(const WebGlObjects& objects) const {
            return _handles.IsOwnedBy(objects);
        }

    private:
        WebGlOwnedHandles _handles;
    };

}  // namespace BECore
