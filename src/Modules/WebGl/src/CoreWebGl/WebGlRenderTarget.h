#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <CoreWebGl/WebGlObjects.h>
#include <cstdint>

namespace BECore {

    /// A colour texture with a framebuffer of its own: sRGB for ColorFormat::Output, GL_RGBA16F for ColorFormat::Rgba16Float. Its content is undefined until something has written it, which
    /// IsWritten() says. It may be held past the backend, which takes its GL objects
    class WebGlRenderTarget final : public IRenderTarget {
    public:
        WebGlRenderTarget(uint32_t width, uint32_t height, ColorFormat format, WebGlObjects& objects, const WebGlHandles& handles)
            : _width(width), _height(height), _colorFormat(format), _handles(objects, handles) {
            objects.AddTarget(*this);
        }
        ~WebGlRenderTarget() override {
            if (WebGlObjects* objects = _handles.GetOwner()) {
                objects->RemoveTarget(*this);
            }
        }

        /// As IRenderer::CreateRenderTarget() for ColorFormat::Output and CreateColorTarget() for another @p format, for the backend whose
        /// resources @p objects owns and whose context takes sides up to @p maxSide. Empty (logged) when a side is zero or too long, or the
        /// context makes none; the caller has asked the device whether the context draws into @p format
        [[nodiscard]] static IntrusivePtr<WebGlRenderTarget> Create(WebGlObjects& objects, uint32_t maxSide, uint32_t width, uint32_t height, ColorFormat format = ColorFormat::Output);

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
            return _colorFormat;
        }
        /// The GL name of the texture; null once the owner is destroyed, and for a float target, which the other backends' ImGui does not show
        void* GetImGuiTextureId() const override {
            if (_colorFormat != ColorFormat::Output) {
                return nullptr;
            }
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
        ColorFormat _colorFormat = ColorFormat::Output;
        bool _written = false;
        WebGlOwnedHandles _handles;
    };

}  // namespace BECore
