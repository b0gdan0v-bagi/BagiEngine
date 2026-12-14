#include "ShaderReplacementCheck.h"

#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Render3D/MaterialPipelines.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>

namespace BECore {

    namespace {

        struct EngineShader {
            ShaderId id;
            PipelineDesc (*make)();
        };

        /// The description the engine draws the shader @p id with, or nullopt when @p id is no shader of the engine's
        Optional<PipelineDesc> FindEngineDesc(ShaderId id) {
            // The blend mode is no part of what a shader has to fit
            if (id == PoolString(ShaderIds::draw2D)) {
                return GpuPainter2D::MakePipelineDesc(BlendMode::Alpha);
            }
            static const Array<EngineShader, 11> kShaders{
                EngineShader{ShaderIds::lit3D, &Renderer3D::MakeLitPipelineDesc},
                EngineShader{ShaderIds::lit3DShadowed, &Renderer3D::MakeShadowedLitPipelineDesc},
                EngineShader{ShaderIds::shadowDepth3D, &Renderer3D::MakeShadowDepthPipelineDesc},
                EngineShader{ShaderIds::lit3DInstanced, &Renderer3D::MakeInstancedLitPipelineDesc},
                EngineShader{ShaderIds::lit3DShadowedInstanced, &Renderer3D::MakeInstancedShadowedLitPipelineDesc},
                EngineShader{ShaderIds::shadowDepth3DInstanced, &Renderer3D::MakeInstancedShadowDepthPipelineDesc},
                EngineShader{ShaderIds::lit3DSurfaceInstanced, &Renderer3D::MakeInstancedSurfaceLitPipelineDesc},
                EngineShader{ShaderIds::lit3DSurfaceShadowedInstanced, &Renderer3D::MakeInstancedSurfaceShadowedLitPipelineDesc},
                EngineShader{ShaderIds::lit3DSkinned, &Renderer3D::MakeSkinnedLitPipelineDesc},
                EngineShader{ShaderIds::lit3DSkinnedShadowed, &Renderer3D::MakeSkinnedShadowedLitPipelineDesc},
                EngineShader{ShaderIds::shadowDepth3DSkinned, &Renderer3D::MakeSkinnedShadowDepthPipelineDesc},
            };
            for (const EngineShader& shader : kShaders) {
                if (shader.id == id) {
                    return shader.make();
                }
            }
            return std::nullopt;
        }

    }  // namespace

    Optional<String> FindShaderReplacementRefusal(ShaderId id, const CompiledShader& previous, const CompiledShader& next) {
        const Optional<PipelineDesc> engine = FindEngineDesc(id);
        const PipelineDesc desc = engine ? *engine : MaterialPipelines::MakeMemberDesc(id);
        const auto check = [&](const CompiledShader& shader) {
            PipelineDesc held = desc;
            if (!engine) {
                held.drawConstantsSize = shader.reflection.drawConstantsSize;
            }
            return ValidatePipelineShader(held, shader.reflection.ToInterface());
        };
        if (!check(previous)) {
            return std::nullopt;
        }
        if (const GpuValidation fits = check(next); !fits) {
            return fits.error();
        }
        if (engine && next.reflection.textureSlots != previous.reflection.textureSlots) {
            return Format("the engine binds {} textures to it by slot, and it now reads {}", previous.reflection.textureSlots, next.reflection.textureSlots);
        }
        return std::nullopt;
    }

}  // namespace BECore
