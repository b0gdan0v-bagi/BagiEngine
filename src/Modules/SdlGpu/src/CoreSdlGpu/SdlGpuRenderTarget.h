#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <CoreSdlGpu/SdlGpuObjects.h>
#include <cstdint>

struct SDL_GPUDevice;
struct SDL_GPUTexture;

namespace BECore {

    /// A colour attachment of its own, in kSdlGpuColorFormat. Its content is undefined until something has written it, which IsWritten() says.
    /// It may be held past the backend, which takes its SDL texture
    class SdlGpuRenderTarget final : public IRenderTarget {
    public:
        SdlGpuRenderTarget(uint32_t width, uint32_t height, SdlGpuObjects& objects, const SdlGpuHandles& handles) : _width(width), _height(height), _handles(objects, handles) {}

        /// As IRenderer::CreateRenderTarget(), on @p device, whose resources @p objects owns. Empty (logged) when a side is zero or too long, or
        /// SDL fails
        [[nodiscard]] static IntrusivePtr<SdlGpuRenderTarget> Create(SDL_GPUDevice& device, SdlGpuObjects& objects, uint32_t width, uint32_t height);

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
        /// The SDL_GPUTexture*, which is what imgui_impl_sdlgpu3 takes; null once the owner is destroyed
        void* GetImGuiTextureId() const override {
            return GetSdlTexture();
        }
        /// Null once the owner is destroyed
        [[nodiscard]] SDL_GPUTexture* GetSdlTexture() const {
            return _handles.Get().texture;
        }
        [[nodiscard]] bool IsOwnedBy(const SdlGpuObjects& objects) const {
            return _handles.IsOwnedBy(objects);
        }

    private:
        uint32_t _width = 0;
        uint32_t _height = 0;
        bool _written = false;
        SdlGpuOwnedHandles _handles;
    };

}  // namespace BECore
