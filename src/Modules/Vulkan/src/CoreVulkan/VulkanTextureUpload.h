#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/TexelContent.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    struct BlockImage;
    struct HdrImage;
    class MipChain;
    class VulkanRendererBackend;
    class VulkanTexture;

    /**
     * Turns RGBA8 pixels or the blocks of a cooked texture in memory into a VulkanTexture: staging buffer, device-local VkImage, view, sampler and
     * descriptor set. Shared by VulkanTextureLoader (pixels decoded from a file) and by CreateTexture() and
     * CreateDataTexture() of VulkanRendererBackend (pixels made by the caller).
     *
     * Records and submits a command buffer of its own, so it runs on the main thread only.
     */
    class VulkanTextureUpload {
    public:
        VulkanTextureUpload() = delete;

        /// @p rgba holds level 0 at the size of @p chain, 4 bytes a texel, R,G,B,A in memory order; @p chain holds the further levels,
        /// built from it for @p content, which also picks the format. @p path names the texture in logs and in GetPath().
        /// The texture is in the Failed state when any step fails, never empty.
        static IntrusivePtr<VulkanTexture> Upload(VulkanRendererBackend& backend, PoolString path, const uint8_t* rgba, const MipChain& chain, TexelContent content);

        /// The same from @p blocks, of a format the backend samples (VulkanRendererBackend::SamplesBlockFormat)
        static IntrusivePtr<VulkanTexture> Upload(VulkanRendererBackend& backend, PoolString path, const BlockImage& blocks);

        /// The levels of @p image as they are, `R16G16B16A16_SFLOAT`; the caller has checked `ValidateHdrImage()` and the device's limits
        static IntrusivePtr<VulkanTexture> Upload(VulkanRendererBackend& backend, PoolString path, const HdrImage& image);

    private:
        struct Levels;

        /// A failed texture for what is refused before any Vulkan call, with @p reason logged
        static IntrusivePtr<VulkanTexture> MakeRefused(PoolString path, const String& reason);
        static IntrusivePtr<VulkanTexture> UploadLevels(VulkanRendererBackend& backend, PoolString path, const Levels& data);
    };

}  // namespace BECore
