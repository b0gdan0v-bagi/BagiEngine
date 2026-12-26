#include "ShaderReplacementCheck.h"

#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Render3D/AmbientOcclusionPass.h>
#include <BECore/Renderer/Render3D/BloomChain.h>
#include <BECore/Renderer/Render3D/DecalPass.h>
#include <BECore/Renderer/Render3D/DepthOfFieldChain.h>
#include <BECore/Renderer/Render3D/LdrChain.h>
#include <BECore/Renderer/Render3D/MaterialPipelines.h>
#include <BECore/Renderer/Render3D/MotionBlurChain.h>
#include <BECore/Renderer/Render3D/MotionPass.h>
#include <BECore/Renderer/Render3D/PostChain.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/ScreenReflectionPass.h>
#include <BECore/Renderer/Render3D/ScreenReflectionSource.h>
#include <BECore/Renderer/Render3D/UpscalePass.h>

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
            if (id == PoolString(ShaderIds::tonemapAces) || id == PoolString(ShaderIds::tonemapAgx)) {
                return PostChain::MakeTonemapPipelineDesc(id == PoolString(ShaderIds::tonemapAgx) ? Tonemap::Agx : Tonemap::Aces);
            }
            if (id == PoolString(ShaderIds::sceneDepthView) || id == PoolString(ShaderIds::sceneNormalView)) {
                return PostChain::MakeViewPipelineDesc(id == PoolString(ShaderIds::sceneNormalView) ? PostView::Normals : PostView::Depth);
            }
            if (id == PoolString(ShaderIds::sceneMotionView)) {
                return PostChain::MakeViewPipelineDesc(PostView::Motion);
            }
            if (id == PoolString(ShaderIds::cameraMotion)) {
                return MotionPass::MakeCameraPipelineDesc();
            }
            if (id == PoolString(ShaderIds::temporalResolve) || id == PoolString(ShaderIds::temporalSharpen)) {
                return TemporalChain::MakePipelineDesc(id == PoolString(ShaderIds::temporalResolve) ? TemporalPass::Resolve : TemporalPass::Sharpen);
            }
            if (id == PoolString(ShaderIds::objectMotion)) {
                return MotionPass::MakeObjectPipelineDesc(false);
            }
            if (id == PoolString(ShaderIds::objectMotionSkinned)) {
                return MotionPass::MakeObjectPipelineDesc(true);
            }
            if (id == PoolString(ShaderIds::objectMotionWind)) {
                return MotionPass::MakeWindPipelineDesc();
            }
            if (id == PoolString(ShaderIds::motionReactive) || id == PoolString(ShaderIds::motionReactiveSkinned)) {
                return MotionPass::MakeReactivePipelineDesc(id == PoolString(ShaderIds::motionReactiveSkinned));
            }
            if (id == PoolString(ShaderIds::motionReactiveBillboard)) {
                return MotionPass::MakeReactiveBillboardPipelineDesc();
            }
            if (id == PoolString(ShaderIds::ambientOcclusion)) {
                return AmbientOcclusionPass::MakeOcclusionPipelineDesc();
            }
            if (id == PoolString(ShaderIds::ambientOcclusionBlur)) {
                return AmbientOcclusionPass::MakeBlurPipelineDesc();
            }
            if (id == PoolString(ShaderIds::upscale)) {
                return UpscalePass::MakePipelineDesc();
            }
            if (id == PoolString(ShaderIds::decal3D) || id == PoolString(ShaderIds::decal3DShadowed)) {
                return DecalPass::MakePipelineDesc(id == PoolString(ShaderIds::decal3DShadowed), BlendMode::Alpha, ColorFormat::Output);
            }
            if (id == PoolString(ShaderIds::sky)) {
                return Renderer3D::MakeSkyPipelineDesc(ColorFormat::Output);
            }
            if (id == PoolString(ShaderIds::particle3D)) {
                return Renderer3D::MakeBillboardPipelineDesc(BlendMode::Alpha, ColorFormat::Output);
            }
            if (id == PoolString(ShaderIds::depthOfFieldPrefilter)) {
                return DepthOfFieldChain::MakePipelineDesc(DepthOfFieldStep::Prefilter);
            }
            if (id == PoolString(ShaderIds::depthOfFieldGather)) {
                return DepthOfFieldChain::MakePipelineDesc(DepthOfFieldStep::Gather);
            }
            if (id == PoolString(ShaderIds::depthOfFieldFill)) {
                return DepthOfFieldChain::MakePipelineDesc(DepthOfFieldStep::Fill);
            }
            if (id == PoolString(ShaderIds::depthOfFieldComposite)) {
                return DepthOfFieldChain::MakePipelineDesc(DepthOfFieldStep::Composite);
            }
            if (id == PoolString(ShaderIds::motionBlurTileX)) {
                return MotionBlurChain::MakePipelineDesc(MotionBlurStep::TileX);
            }
            if (id == PoolString(ShaderIds::motionBlurTileY)) {
                return MotionBlurChain::MakePipelineDesc(MotionBlurStep::TileY);
            }
            if (id == PoolString(ShaderIds::motionBlurNeighbors)) {
                return MotionBlurChain::MakePipelineDesc(MotionBlurStep::Neighbors);
            }
            if (id == PoolString(ShaderIds::motionBlurGather)) {
                return MotionBlurChain::MakePipelineDesc(MotionBlurStep::Gather);
            }
            if (id == PoolString(ShaderIds::bloomThreshold)) {
                return BloomChain::MakePipelineDesc(BloomStep::Threshold);
            }
            if (id == PoolString(ShaderIds::bloomDownsample)) {
                return BloomChain::MakePipelineDesc(BloomStep::Downsample);
            }
            if (id == PoolString(ShaderIds::bloomUpsample)) {
                return BloomChain::MakePipelineDesc(BloomStep::Upsample);
            }
            if (id == PoolString(ShaderIds::screenReflectionCopy)) {
                return ScreenReflectionSource::MakeCopyPipelineDesc();
            }
            if (id == PoolString(ShaderIds::screenReflectionDownsample)) {
                return ScreenReflectionSource::MakeDownsamplePipelineDesc();
            }
            if (id == PoolString(ShaderIds::lit3DReflectInstanced)) {
                return ScreenReflectionPass::MakePipelineDesc(CullMode::Back);
            }
            if (id == PoolString(ShaderIds::fxaa)) {
                return LdrChain::MakePipelineDesc(LdrPass::Fxaa);
            }
            if (id == PoolString(ShaderIds::colorGradeLut)) {
                return LdrChain::MakePipelineDesc(LdrPass::GradeLut);
            }
            if (id == PoolString(ShaderIds::colorGradeVignette)) {
                return LdrChain::MakePipelineDesc(LdrPass::GradeVignette);
            }
            if (id == PoolString(ShaderIds::colorGradeLutVignette)) {
                return LdrChain::MakePipelineDesc(LdrPass::GradeLutVignette);
            }
            static const Array<EngineShader, 18> kShaders{
                EngineShader{ShaderIds::lit3D, &Renderer3D::MakeLitPipelineDesc},
                EngineShader{ShaderIds::lit3DShadowed, &Renderer3D::MakeShadowedLitPipelineDesc},
                EngineShader{ShaderIds::shadowDepth3D, &Renderer3D::MakeShadowDepthPipelineDesc},
                EngineShader{ShaderIds::lit3DInstanced, &Renderer3D::MakeInstancedLitPipelineDesc},
                EngineShader{ShaderIds::lit3DShadowedInstanced, &Renderer3D::MakeInstancedShadowedLitPipelineDesc},
                EngineShader{ShaderIds::shadowDepth3DInstanced, &Renderer3D::MakeInstancedShadowDepthPipelineDesc},
                EngineShader{ShaderIds::shadowDepth3DCutoutInstanced, &Renderer3D::MakeInstancedCutoutShadowDepthPipelineDesc},
                EngineShader{ShaderIds::shadowDepth3DWindInstanced, &Renderer3D::MakeInstancedWindShadowDepthPipelineDesc},
                EngineShader{ShaderIds::lit3DSurfaceInstanced, &Renderer3D::MakeInstancedSurfaceLitPipelineDesc},
                EngineShader{ShaderIds::lit3DSurfaceShadowedInstanced, &Renderer3D::MakeInstancedSurfaceShadowedLitPipelineDesc},
                EngineShader{ShaderIds::lit3DSurfaceFadeInstanced, &Renderer3D::MakeInstancedFadeLitPipelineDesc},
                EngineShader{ShaderIds::lit3DSurfaceShadowedFadeInstanced, &Renderer3D::MakeInstancedShadowedFadeLitPipelineDesc},
                EngineShader{ShaderIds::shadowDepth3DFadeInstanced, &Renderer3D::MakeInstancedFadeShadowDepthPipelineDesc},
                EngineShader{ShaderIds::lit3DSkinned, &Renderer3D::MakeSkinnedLitPipelineDesc},
                EngineShader{ShaderIds::lit3DSkinnedShadowed, &Renderer3D::MakeSkinnedShadowedLitPipelineDesc},
                EngineShader{ShaderIds::shadowDepth3DSkinned, &Renderer3D::MakeSkinnedShadowDepthPipelineDesc},
                EngineShader{ShaderIds::lit3DSkinnedFade, &Renderer3D::MakeSkinnedFadeLitPipelineDesc},
                EngineShader{ShaderIds::lit3DSkinnedShadowedFade, &Renderer3D::MakeSkinnedShadowedFadeLitPipelineDesc},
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
        const auto check = [&](const PipelineDesc& desc, const CompiledShader& shader) {
            PipelineDesc held = desc;
            if (!engine) {
                held.drawConstantsSize = shader.reflection.drawConstantsSize;
            }
            return ValidatePipelineShader(held, shader.reflection.ToInterface());
        };
        // A game's shader is a material's, of a sprite or of a surface; the Frame blocks of the two differ, so no build fits both
        PipelineDesc desc = engine ? *engine : GpuPainter2D::MakeSpritePipelineDesc(id, BlendMode::Alpha, 0);
        const bool surface = !engine && !check(desc, previous);
        if (surface) {
            desc = MaterialPipelines::MakeMemberDesc(id, previous.reflection.frameConstantsSize);
        }
        if (!check(desc, previous)) {
            return std::nullopt;
        }
        // Each of the two may declare the Frame block with the local lights or without
        if (surface) {
            desc = MaterialPipelines::MakeMemberDesc(id, next.reflection.frameConstantsSize);
        }
        if (const GpuValidation fits = check(desc, next); !fits) {
            return fits.error();
        }
        if (engine && next.reflection.textureSlots != previous.reflection.textureSlots) {
            return Format("the engine binds {} textures to it by slot, and it now reads {}", previous.reflection.textureSlots, next.reflection.textureSlots);
        }
        return std::nullopt;
    }

}  // namespace BECore
