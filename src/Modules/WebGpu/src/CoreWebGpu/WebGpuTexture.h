#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TexelContent.h>
#include <BECore/Renderer/TextureMips.h>
#include <CoreWebGpu/WebGpuResources.h>
#include <cstdint>

namespace BECore {

    class IRenderer;
    class MipChain;

    /// What a backend gives to make a texture with
    struct WebGpuTextureContext {
        WGPUDevice device = nullptr;
        WGPUQueue queue = nullptr;
        /// The longest side the device takes
        uint32_t maxSide = 0;
        /// Where the texture is registered
        WebGpuResources& resources;
    };

    /// A texture from pixels, in memory or of a file, with the mip levels of MipChain, or from the blocks of a cooked file. It may be held past
    /// the backend, which takes its GPU texture
    class WebGpuTexture final : public ITexture {
    public:
        WebGpuTexture(PoolString path, uint32_t width, uint32_t height, uint32_t mipLevels, uint64_t memoryUsage, WebGpuResources& resources, WebGpuImage image)
            : _path(path), _width(width), _height(height), _mipLevels(mipLevels), _memoryUsage(memoryUsage) {
            _image.emplace(resources, std::move(image));
        }
        /// The texture of the file @p path that could not be loaded: Failed, without a size and a GPU texture, so nothing draws it
        explicit WebGpuTexture(PoolString path) : _path(path) {}

        /// As IRenderer::CreateTexture() of @p renderer; the texture reports @p path. The pixels count as uploaded by @p renderer.
        /// @p content picks the format and the average of the mip levels. Empty (logged) when a side is zero or too long
        [[nodiscard]] static IntrusivePtr<WebGpuTexture> Create(IRenderer& renderer, const WebGpuTextureContext& context, PoolString path, const uint8_t* rgba, uint32_t width, uint32_t height,
                                                                TextureMips mips, TexelContent content);

        /// The same with level 0 at the size of @p chain, which holds the further levels, built from @p rgba for @p content
        [[nodiscard]] static IntrusivePtr<WebGpuTexture> Create(IRenderer& renderer, const WebGpuTextureContext& context, PoolString path, const uint8_t* rgba, const MipChain& chain,
                                                                TexelContent content);

        /// The same from @p blocks, of a format the device samples (WebGpuRendererBackend::SamplesBlockFormat). Empty (logged) also for sides
        /// that are no whole blocks, which the API takes no block texture of, and for bytes that are not those of the levels
        [[nodiscard]] static IntrusivePtr<WebGpuTexture> Create(IRenderer& renderer, const WebGpuTextureContext& context, PoolString path, const BlockImage& blocks);

        /// The same from the levels of @p image as they are, RGBA16F: empty (logged) for an image that fails ValidateHdrImage() or a side past
        /// the device's
        [[nodiscard]] static IntrusivePtr<WebGpuTexture> Create(IRenderer& renderer, const WebGpuTextureContext& context, PoolString path, const HdrImage& image);

        ResourceState GetState() const override {
            return _image ? ResourceState::Loaded : ResourceState::Failed;
        }
        PoolString GetPath() const override {
            return _path;
        }
        uint64_t GetMemoryUsage() const override {
            return _image ? _memoryUsage : 0;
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
        /// The view of the texture, which is what an ImTextureID holds
        void* GetNativeHandle() const override {
            return GetView();
        }
        bool TakeContent(ITexture& fresh) override;
        /// Null once the owner is destroyed, and for a texture that failed
        [[nodiscard]] WGPUTexture GetTexture() const {
            return _image ? _image->GetTexture() : nullptr;
        }
        /// Null as GetTexture()
        [[nodiscard]] WGPUTextureView GetView() const {
            return _image ? _image->GetView() : nullptr;
        }
        [[nodiscard]] bool IsOwnedBy(const WebGpuResources& resources) const {
            return _image && _image->IsOwnedBy(resources);
        }
        /// Of the image the view is of (WebGpuImage::serial), 0 for a texture that failed
        [[nodiscard]] uint64_t GetImageSerial() const {
            return _image ? _image->GetSerial() : 0;
        }

    private:
        PoolString _path;
        uint32_t _width = 0;
        uint32_t _height = 0;
        uint32_t _mipLevels = 1;
        uint64_t _memoryUsage = 0;  // the bytes of every level
        // Empty for a texture that failed
        Optional<WebGpuOwnedImage> _image;
    };

}  // namespace BECore
