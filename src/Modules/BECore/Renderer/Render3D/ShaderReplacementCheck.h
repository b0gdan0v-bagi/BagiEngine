#pragma once

#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Shader/CompiledShader.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief Why the build @p next of the shader @p id must not take the place of @p previous in a running program, or nullopt
     *
     * The shader is held to the pipeline description the engine draws it with: that of `Renderer3D` or `GpuPainter2D` for a name of `ShaderIds`,
     * else that of a sprite material (`GpuPainter2D::MakeSpritePipelineDesc`) when `previous` fits it, else that of the material family member its
     * name is (`MaterialPipelines::MakeMemberDesc`); a material's shader has a draw block of its own size, since the material packs its values into
     * whatever block there is. Refused: a `next` that no longer fits where `previous` did, and for a shader of the engine one that reads another
     * number of textures, whose slots the engine binds by number. A shader whose `previous` fits no such description is a game's own, and any
     * build of it is taken.
     */
    [[nodiscard]] Optional<String> FindShaderReplacementRefusal(ShaderId id, const CompiledShader& previous, const CompiledShader& next);

}  // namespace BECore
