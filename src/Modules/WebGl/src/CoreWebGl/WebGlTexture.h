#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TexelContent.h>
#include <BECore/Renderer/TextureMips.h>
#include <CoreWebGl/WebGlObjects.h>
#include <cstdint>

namespace BECore {

    class IRenderer;
    class MipChain;

    /// A texture from pixels, in memory or of a file, with the mip levels of MipChain, or from the blocks of a cooked file. It may be held past
    /// the backend, which takes its GL texture
    class WebGlTexture final : public ITexture {
    public:
        WebGlTexture(PoolString path, uint32_t width, uint32_t height, uint32_t mipLevels, uint64_t memoryUsage, WebGlObjects& objects, const WebGlHandles& handles)
            : _path(path), _width(width), _height(height), _mipLevels(mipLevels), _memoryUsage(memoryUsage) {
            _handles.emplace(objects, handles);
        }
        /// The texture of the file @p path that could not be loaded: Failed, without a size and a GL texture, so nothing draws it
        explicit WebGlTexture(PoolString path) : _path(path) {}

        /// As IRenderer::CreateTexture() of @p renderer, whose resources @p objects owns and whose context takes sides up to @p maxSide; the
        /// texture reports @p path. The pixels count as uploaded by @p renderer. @p content picks the format and the average of the mip
        /// levels. Empty (logged) when a side is zero or too long, or the context makes none
        [[nodiscard]] static IntrusivePtr<WebGlTexture> Create(IRenderer& renderer, WebGlObjects& objects, uint32_t maxSide, PoolString path, const uint8_t* rgba, uint32_t width, uint32_t height,
                                                               TextureMips mips, TexelContent content);

        /// The same with level 0 at the size of @p chain, which holds the further levels, built from @p rgba for @p content
        [[nodiscard]] static IntrusivePtr<WebGlTexture> Create(IRenderer& renderer, WebGlObjects& objects, uint32_t maxSide, PoolString path, const uint8_t* rgba, const MipChain& chain,
                                                               TexelContent content);

        /// The same from @p blocks, of a format the context samples (WebGlRendererBackend::SamplesBlockFormat)
        [[nodiscard]] static IntrusivePtr<WebGlTexture> Create(IRenderer& renderer, WebGlObjects& objects, uint32_t maxSide, PoolString path, const BlockImage& blocks);

        /// The same from the levels of @p image as they are, `GL_RGBA16F` (filtered linearly in WebGL 2 without an extension): empty (logged)
        /// for an image that fails ValidateHdrImage(), a side past @p maxSide or a context that makes no texture. Not made again after a lost context
        [[nodiscard]] static IntrusivePtr<WebGlTexture> Create(IRenderer& renderer, WebGlObjects& objects, uint32_t maxSide, PoolString path, const HdrImage& image);

        /// Pixels again for a texture a lost context emptied (WebGlObjects::Lose()), uploaded as Create() does: the holders keep the object.
        /// False (logged) when the pixels cannot be taken or the context makes no texture
        bool Remake(IRenderer& renderer, uint32_t maxSide, const uint8_t* rgba, const MipChain& chain);
        /// The same from blocks: a cooked file may be there, or gone, since the texture was made
        bool Remake(IRenderer& renderer, uint32_t maxSide, const BlockImage& blocks);

        ResourceState GetState() const override {
            return _handles ? ResourceState::Loaded : ResourceState::Failed;
        }
        PoolString GetPath() const override {
            return _path;
        }
        uint64_t GetMemoryUsage() const override {
            return _handles ? _memoryUsage : 0;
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
        /// The GL name as a pointer, which is what an ImTextureID holds
        void* GetNativeHandle() const override {
            return reinterpret_cast<void*>(static_cast<uintptr_t>(GetGlTexture()));
        }
        bool TakeContent(ITexture& fresh) override;
        /// 0 once the owner is destroyed, and for a texture that failed
        [[nodiscard]] uint32_t GetGlTexture() const {
            return _handles ? _handles->Get().texture : 0;
        }
        [[nodiscard]] bool IsOwnedBy(const WebGlObjects& objects) const {
            return _handles && _handles->IsOwnedBy(objects);
        }

    private:
        struct Uploaded {
            WebGlHandles handles;
            uint32_t width = 0;
            uint32_t height = 0;
            uint32_t mipLevels = 0;
            uint64_t memoryUsage = 0;
        };

        // The GL texture of @p rgba with the levels of @p chain; empty (logged) when a side is zero or too long, or the context makes none
        [[nodiscard]] static Optional<Uploaded> Upload(IRenderer& renderer, uint32_t maxSide, const uint8_t* rgba, const MipChain& chain, TexelContent content);
        // The same of @p blocks
        [[nodiscard]] static Optional<Uploaded> Upload(IRenderer& renderer, uint32_t maxSide, const BlockImage& blocks);
        // The same of the levels of @p image
        [[nodiscard]] static Optional<Uploaded> Upload(IRenderer& renderer, uint32_t maxSide, const HdrImage& image);
        [[nodiscard]] static IntrusivePtr<WebGlTexture> Wrap(PoolString path, WebGlObjects& objects, const Optional<Uploaded>& uploaded);
        // Takes what Remake() made; false when it made nothing
        bool Take(const Optional<Uploaded>& uploaded);

        PoolString _path;
        uint32_t _width = 0;
        uint32_t _height = 0;
        uint32_t _mipLevels = 1;
        uint64_t _memoryUsage = 0;  // the bytes of every level
        // Empty for a texture that failed
        Optional<WebGlOwnedHandles> _handles;
    };

}  // namespace BECore
