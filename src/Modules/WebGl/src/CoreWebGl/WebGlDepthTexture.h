#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/IGpuDepthTexture.h>
#include <CoreWebGl/WebGlObjects.h>
#include <cstdint>

namespace BECore {

    /// A 32-bit float depth texture, sampled nearest and without a comparison
    class WebGlDepthTexture final : public IGpuDepthTexture {
    public:
        WebGlDepthTexture(uint32_t width, uint32_t height, WebGlObjects& objects, const WebGlHandles& handles) : _width(width), _height(height), _handles(objects, handles) {}

        /// As IGpuDevice::CreateDepthTexture(), for the backend whose resources @p objects owns and whose context takes sides up to
        /// @p maxSide. Empty (logged) when a side is zero or too long, or the context makes none
        [[nodiscard]] static IntrusivePtr<WebGlDepthTexture> Create(WebGlObjects& objects, uint32_t maxSide, uint32_t width, uint32_t height);

        uint32_t GetWidth() const override {
            return _width;
        }
        uint32_t GetHeight() const override {
            return _height;
        }
        DepthFormat GetFormat() const override {
            return DepthFormat::Depth32Float;
        }
        /// A pass has had it as its depth attachment
        [[nodiscard]] bool IsWritten() const {
            return _written;
        }
        void MarkWritten() {
            _written = true;
        }
        /// 0 once the owner is destroyed
        [[nodiscard]] uint32_t GetGlTexture() const {
            return _handles.Get().texture;
        }
        [[nodiscard]] bool IsOwnedBy(const WebGlObjects& objects) const {
            return _handles.IsOwnedBy(objects);
        }

    private:
        uint32_t _width = 0;
        uint32_t _height = 0;
        bool _written = false;
        WebGlOwnedHandles _handles;
    };

}  // namespace BECore
