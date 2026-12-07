#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/TexelContent.h>
#include <BECore/Renderer/TextureMips.h>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace BECore {

    class VulkanRendererBackend;
    class VulkanTexture;

    /**
     * Turns RGBA8 pixels in memory into a VulkanTexture: staging buffer, device-local VkImage, view, sampler and
     * descriptor set. Shared by VulkanTextureLoader (pixels decoded from a file) and by CreateTexture() and
     * CreateDataTexture() of VulkanRendererBackend (pixels made by the caller).
     *
     * Records and submits a command buffer of its own, so it runs on the main thread only.
     */
    class VulkanTextureUpload {
    public:
        VulkanTextureUpload() = delete;

        /// @p rgba holds width * height * 4 bytes, R,G,B,A in memory order. @p path names the texture in logs and in GetPath().
        /// The levels of the mip chain @p mips allows are built here (MipChain) and uploaded with level 0; @p content picks the format and the
        /// average of the levels.
        /// The texture is in the Failed state when any step fails, never empty.
        static IntrusivePtr<VulkanTexture> Upload(VulkanRendererBackend& backend, PoolString path, const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips,
                                                  TexelContent content);
    };

}  // namespace BECore
