#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/TextureSampling.h>
#include <cstdint>

namespace BECore {

    /// A 2D texture with immutable storage of @p levels levels in the GL format @p internalFormat, sampled trilinearly and clamped to the
    /// edge. It is left bound to texture unit 0, for the upload; 0 when the context makes none. The sizes are ones the context takes
    [[nodiscard]] uint32_t CreateWebGlTexture(uint32_t internalFormat, uint32_t width, uint32_t height, uint32_t levels);

    /// The GL internal format of blocks of @p format, sRGB as every block texture is colour
    [[nodiscard]] uint32_t WebGlBlockFormat(TextureBlockFormat format);

    /// Whether the context of now samples blocks of @p format. In a page it turns the extension of the format on, without which the context
    /// takes no texture of it
    [[nodiscard]] bool EnableWebGlBlockFormat(TextureBlockFormat format);

    /// Whether the context of now draws into a GL_RGBA16F texture and samples it with a linear filter: the extension EXT_color_buffer_float, which a page
    /// has to turn on and a context of OpenGL ES 3.0 may lack
    [[nodiscard]] bool EnableWebGlFloatTargets();

    /// The highest anisotropy level the context of now samples a texture at, up to kMaxTextureAnisotropy; 1 without the extension
    /// EXT_texture_filter_anisotropic, which a page has to turn on
    [[nodiscard]] uint32_t EnableWebGlAnisotropy();

    /// A sampler object that reads a texture as @p sampling says, trilinearly; 0 when the context makes none. A level above 1 is one
    /// EnableWebGlAnisotropy() allows
    [[nodiscard]] uint32_t CreateWebGlSampler(const TextureSampling& sampling);

    /// A framebuffer whose colour is level 0 of @p texture, left bound; 0 when GL takes none
    [[nodiscard]] uint32_t CreateWebGlFramebuffer(uint32_t texture);

    /// Fills the colour of @p framebuffer, left bound, with @p linearColor. The scissor test is off after it: a clear would obey it
    void ClearWebGlColor(uint32_t framebuffer, const Vec4& linearColor);

    /// An offset into a bound buffer as GL takes it: a pointer
    [[nodiscard]] inline const void* WebGlBufferOffset(int64_t bytes) {
        return reinterpret_cast<const void*>(static_cast<uintptr_t>(bytes));
    }

    /// The GL target a buffer of @p usage is bound to
    [[nodiscard]] uint32_t WebGlBufferTarget(BufferUsage usage);

    /// A buffer of @p size bytes with the GL usage @p hint, left bound to WebGlBufferTarget(); 0 when the context makes none. The bytes
    /// are zero in WebGL and undefined in OpenGL ES. It unbinds the vertex array, which the binding of an index buffer would otherwise change
    [[nodiscard]] uint32_t CreateWebGlBuffer(BufferUsage usage, uint32_t size, uint32_t hint);

}  // namespace BECore
