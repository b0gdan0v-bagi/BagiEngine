#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TexelContent.h>
#include <BECore/Renderer/TextureMips.h>
#include <CoreSdlGpu/SdlGpuObjects.h>
#include <cstdint>

struct SDL_GPUDevice;
struct SDL_GPUTexture;

namespace BECore {

    class IRenderer;
    class MipChain;

    /// A texture from pixels, in memory or of a file, with the mip levels of MipChain, or from the blocks of a cooked file. It may be held past
    /// the backend, which takes its SDL texture
    class SdlGpuTexture final : public ITexture {
    public:
        SdlGpuTexture(PoolString path, uint32_t width, uint32_t height, uint32_t mipLevels, uint64_t memoryUsage, SdlGpuObjects& objects, const SdlGpuHandles& handles)
            : _path(path), _width(width), _height(height), _mipLevels(mipLevels), _memoryUsage(memoryUsage) {
            _handles.emplace(objects, handles);
        }
        /// The texture of the file @p path that could not be loaded: Failed, without a size and an SDL texture, so nothing draws it
        explicit SdlGpuTexture(PoolString path) : _path(path) {}

        /// As IRenderer::CreateTexture() of @p renderer, whose device is @p device and whose resources @p objects owns; the texture reports
        /// @p path. The pixels count as uploaded by @p renderer. @p content picks the format and the average of the mip levels. Empty (logged)
        /// when a side is zero or too long, or SDL fails
        [[nodiscard]] static IntrusivePtr<SdlGpuTexture> Create(IRenderer& renderer, SDL_GPUDevice& device, SdlGpuObjects& objects, PoolString path, const uint8_t* rgba, uint32_t width,
                                                                uint32_t height, TextureMips mips, TexelContent content);

        /// The same with level 0 at the size of @p chain, which holds the further levels, built from @p rgba for @p content
        [[nodiscard]] static IntrusivePtr<SdlGpuTexture> Create(IRenderer& renderer, SDL_GPUDevice& device, SdlGpuObjects& objects, PoolString path, const uint8_t* rgba, const MipChain& chain,
                                                                TexelContent content);

        /// The same from @p blocks, of a format the device samples (SdlGpuRendererBackend::SamplesBlockFormat)
        [[nodiscard]] static IntrusivePtr<SdlGpuTexture> Create(IRenderer& renderer, SDL_GPUDevice& device, SdlGpuObjects& objects, PoolString path, const BlockImage& blocks);

        /// The same from the levels of @p image as they are, `kSdlGpuFloatColorFormat`: empty (logged) for an image that fails ValidateHdrImage(), a
        /// side past kSdlGpuMaxTextureSide, a device that does not sample the format and an SDL failure
        [[nodiscard]] static IntrusivePtr<SdlGpuTexture> Create(IRenderer& renderer, SDL_GPUDevice& device, SdlGpuObjects& objects, PoolString path, const HdrImage& image);

        ResourceState GetState() const override {
            return _handles ? ResourceState::Loaded : ResourceState::Failed;
        }
        PoolString GetPath() const override {
            return _path;
        }
        uint64_t GetMemoryUsage() const override {
            return _memoryUsage;
        }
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
        bool TakeContent(ITexture& fresh) override;
        /// Null once the owner is destroyed, and for a texture that failed
        [[nodiscard]] SDL_GPUTexture* GetSdlTexture() const {
            return _handles ? _handles->Get().texture : nullptr;
        }
        [[nodiscard]] bool IsOwnedBy(const SdlGpuObjects& objects) const {
            return _handles && _handles->IsOwnedBy(objects);
        }

    private:
        PoolString _path;
        uint32_t _width = 0;
        uint32_t _height = 0;
        uint32_t _mipLevels = 1;
        uint64_t _memoryUsage = 0;  // the bytes of every level
        // Empty for a texture that failed
        Optional<SdlGpuOwnedHandles> _handles;
    };

}  // namespace BECore
