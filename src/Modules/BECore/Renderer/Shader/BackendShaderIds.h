#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>

namespace BECore {

    /// The shaders of `config/shaders/` that only a backend names: a `PipelineDesc` cannot ask for them, so they are not in `ShaderIds`
    struct BackendShaderIds {
        static constexpr auto imGui = "ImGui"_intern;                  ///< the ImGui pipeline of SDL GPU, WebGL and WebGPU
        static constexpr auto emptyFragment = "EmptyFragment"_intern;  ///< the fragment stage of a shader that has none: SDL and GL refuse a pipeline without one
    };

}  // namespace BECore
