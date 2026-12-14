#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ShaderLibrary;

    /// The GLSL ES program of a shader as the WebGL device links it: the interface and the text of each stage, views into the blobs of the library
    struct GlslEsProgram {
        ShaderInterface declared;
        /// The text of a blob has no terminator: whoever hands it to GL passes the length
        StringView vertex;
        StringView fragment;
    };

    /**
     * @brief The `GlslEs` stage texts of the shader @p id of @p library, compiling it on its first use through `Resolve`
     *
     * A shader with no fragment stage takes the fragment text of `EmptyFragment`, as GL refuses a program without one. A shader the library lacks,
     * or one with no `GlslEs` blob (a desktop run makes none: only a cook does), is nothing; the second case is one `LOG_ERROR` that names the shader.
     * The views live as long as the library keeps the shader (`ShaderLibrary`).
     */
    [[nodiscard]] Optional<GlslEsProgram> FindGlslEsProgram(ShaderLibrary& library, ShaderId id);

}  // namespace BECore
