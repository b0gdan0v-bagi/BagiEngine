#pragma once

#include <cstdint>

namespace BECore {

    /// A 2D texture with immutable storage of @p levels levels in the GL format @p internalFormat, sampled trilinearly and clamped to the
    /// edge. It is left bound to texture unit 0, for the upload; 0 when the context makes none. The sizes are ones the context takes
    [[nodiscard]] uint32_t CreateWebGlTexture(uint32_t internalFormat, uint32_t width, uint32_t height, uint32_t levels);

    /// A framebuffer whose colour is level 0 of @p texture, left bound; 0 when GL takes none
    [[nodiscard]] uint32_t CreateWebGlFramebuffer(uint32_t texture);

}  // namespace BECore
