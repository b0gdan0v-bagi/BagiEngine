#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ShaderLibrary;

    /// The WGSL of a shader as a WebGPU device takes it: the interface and a module per stage, views into the blobs of the library
    struct WgslProgram {
        ShaderInterface declared;
        /// A module holds one entry point, so a pipeline need not name it. The text has no terminator
        StringView vertex;
        /// Empty for a shader with no fragment stage: WebGPU takes a pipeline without one
        StringView fragment;
    };

    /**
     * @brief The `Wgsl` modules of the shader @p id of @p library, compiling it on its first use through `Resolve`
     *
     * A shader the library lacks, or one without the `Wgsl` blob of a stage it has (a desktop run makes none: only a cook does), is nothing; the
     * second case is one `LOG_ERROR` that names the shader. The views live as long as the library keeps the shader (`ShaderLibrary`).
     */
    [[nodiscard]] Optional<WgslProgram> FindWgslProgram(ShaderLibrary& library, ShaderId id);

}  // namespace BECore
