#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <CoreWebGl/WebGlObjects.h>
#include <cstdint>

namespace BECore {

    /// An sRGB colour texture with a framebuffer of its own. Its content is undefined until something has written it, which IsWritten() says.
    /// It may be held past the backend, which takes its GL objects
    class WebGlRenderTarget final : public IRenderTarget {
    public:
        WebGlRenderTarget(uint32_t width, uint32_t height, WebGlObjects& objects, const WebGlHandles& handles) : _width(width), _height(height), _handles(objects, handles) {
            objects.AddTarget(*this);
        }
        ~WebGlRenderTarget() override {
            if (WebGlObjects* objects = _handles.GetOwner()) {
                objects->RemoveTarget(*this);
            }
        }

        /// As IRenderer::CreateRenderTarget(), for the backend whose resources @p objects owns and whose context takes sides up to
        /// @p maxSide. Empty (logged) when a side is zero or too long, or the context makes none
        [[nodiscard]] static IntrusivePtr<WebGlRenderTarget> Create(WebGlObjects& objects, uint32_t maxSide, uint32_t width, uint32_t height);

        /// Storage of its size in the context of now, for a target a lost context emptied (WebGlObjects::Lose()); its content is undefined
        /// again. False (logged) when the context makes none
        bool Remake();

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
        ColorFormat GetColorFormat() const override {
            return ColorFormat::Output;
        }
        /// The GL name of the texture; null once the owner is destroyed
        void* GetImGuiTextureId() const override {
            return reinterpret_cast<void*>(static_cast<uintptr_t>(GetGlTexture()));
        }
        /// 0 once the owner is destroyed
        [[nodiscard]] uint32_t GetGlTexture() const {
            return _handles.Get().texture;
        }
        /// 0 once the owner is destroyed
        [[nodiscard]] uint32_t GetGlFramebuffer() const {
            return _handles.Get().framebuffer;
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
