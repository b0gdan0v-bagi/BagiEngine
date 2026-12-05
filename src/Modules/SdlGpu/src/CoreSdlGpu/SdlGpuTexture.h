#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TextureMips.h>
#include <CoreSdlGpu/SdlGpuObjects.h>
#include <cstdint>

struct SDL_GPUDevice;
struct SDL_GPUTexture;

namespace BECore {

    class IRenderer;

    /// A texture from pixels in memory, with the mip levels of MipChain. It may be held past the backend, which takes its SDL texture
    class SdlGpuTexture final : public ITexture {
    public:
        SdlGpuTexture(uint32_t width, uint32_t height, uint32_t mipLevels, SdlGpuObjects& objects, const SdlGpuHandles& handles)
            : _width(width), _height(height), _mipLevels(mipLevels), _handles(objects, handles) {}

        /// As IRenderer::CreateTexture() of @p renderer, whose device is @p device and whose resources @p objects owns. The pixels count as
        /// uploaded by @p renderer. Empty (logged) when a side is zero or too long, or SDL fails
        [[nodiscard]] static IntrusivePtr<SdlGpuTexture> Create(IRenderer& renderer, SDL_GPUDevice& device, SdlGpuObjects& objects, const uint8_t* rgba, uint32_t width, uint32_t height,
                                                                TextureMips mips);

        ResourceState GetState() const override {
            return ResourceState::Loaded;
        }
        PoolString GetPath() const override {
            return TexturePaths::memory;
        }
        uint64_t GetMemoryUsage() const override;
        PoolString GetTypeName() const override;
        float GetWidth() const override {
            return static_cast<float>(_width);
        }
        float GetHeight() const override {
            return static_cast<float>(_height);
        }
        uint32_t GetMipLevelCount() const override {
            return _mipLevels;
        }
        void* GetNativeHandle() const override {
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
        uint32_t _mipLevels = 1;
        SdlGpuOwnedHandles _handles;
    };

}  // namespace BECore
