#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Render3D/LdrChain.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/ShaderReplacementCheck.h>
#include <BECore/Renderer/Render3D/Vertex3D.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The build of a shader that declares exactly what @p desc describes
        CompiledShader MakeFitting(const PipelineDesc& desc, uint32_t textureSlots) {
            CompiledShader shader;
            shader.reflection.frameConstantsSize = desc.frameConstantsSize;
            shader.reflection.drawConstantsSize = desc.drawConstantsSize;
            shader.reflection.storageStride = desc.storageStride;
            shader.reflection.fragmentStage = desc.colorAttachment;
            shader.reflection.textureSlots = textureSlots;
            for (const VertexLayout* layout : {&desc.vertexLayout, &desc.instanceLayout}) {
                for (const VertexAttribute& attribute : layout->attributes) {
                    shader.reflection.vertexLocations.push_back(attribute.location);
                }
            }
            return shader;
        }

        /// A location no layout of the engine has
        constexpr uint32_t kUnknownLocation = 15;

    }  // namespace

    TEST(ShaderReplacementCheckTest, AShaderOfTheEngineKeepsTheBlocksItsPipelineWasDescribedWith) {
        const std::initializer_list<PipelineDesc> descriptions{
            Renderer3D::MakeLitPipelineDesc(),
            Renderer3D::MakeShadowedLitPipelineDesc(),
            Renderer3D::MakeShadowDepthPipelineDesc(),
            Renderer3D::MakeInstancedLitPipelineDesc(),
            Renderer3D::MakeInstancedShadowedLitPipelineDesc(),
            Renderer3D::MakeInstancedShadowDepthPipelineDesc(),
            Renderer3D::MakeInstancedSurfaceLitPipelineDesc(),
            Renderer3D::MakeInstancedSurfaceShadowedLitPipelineDesc(),
            Renderer3D::MakeSkinnedLitPipelineDesc(),
            Renderer3D::MakeSkinnedShadowedLitPipelineDesc(),
            Renderer3D::MakeSkinnedShadowDepthPipelineDesc(),
            Renderer3D::MakeSkyPipelineDesc(ColorFormat::Output),
            Renderer3D::MakeBillboardPipelineDesc(BlendMode::Alpha, ColorFormat::Output),
            GpuPainter2D::MakePipelineDesc(BlendMode::Add),
        };
        for (const PipelineDesc& desc : descriptions) {
            const CompiledShader previous = MakeFitting(desc, 1);
            CompiledShader grown = previous;
            grown.reflection.frameConstantsSize += kConstantsAlignment;

            EXPECT_FALSE(FindShaderReplacementRefusal(desc.shader, previous, previous)) << String(desc.shader.ToStringView()).c_str();
            EXPECT_TRUE(FindShaderReplacementRefusal(desc.shader, previous, grown)) << String(desc.shader.ToStringView()).c_str();
        }
    }

    TEST(ShaderReplacementCheckTest, AShaderOfTheEngineKeepsItsTextureSlots) {
        const PipelineDesc desc = Renderer3D::MakeLitPipelineDesc();

        EXPECT_TRUE(FindShaderReplacementRefusal(desc.shader, MakeFitting(desc, 1), MakeFitting(desc, 2)));
    }

    TEST(ShaderReplacementCheckTest, TheLdrShadersAreOfTheEngineAndKeepTheirFrameBlocks) {
        for (const LdrPass pass : {LdrPass::Fxaa, LdrPass::GradeLut, LdrPass::GradeVignette, LdrPass::GradeLutVignette}) {
            const PipelineDesc desc = LdrChain::MakePipelineDesc(pass);
            const CompiledShader previous = MakeFitting(desc, 1);
            CompiledShader grown = previous;
            grown.reflection.frameConstantsSize += kConstantsAlignment;
            CompiledShader drawBlock = previous;
            drawBlock.reflection.drawConstantsSize = kConstantsAlignment;

            EXPECT_FALSE(FindShaderReplacementRefusal(desc.shader, previous, previous)) << String(desc.shader.ToStringView()).c_str();
            EXPECT_TRUE(FindShaderReplacementRefusal(desc.shader, previous, grown)) << String(desc.shader.ToStringView()).c_str();
            // A game's shader may add a Draw block; an engine pass has none
            EXPECT_TRUE(FindShaderReplacementRefusal(desc.shader, previous, drawBlock)) << String(desc.shader.ToStringView()).c_str();
        }
    }

    TEST(ShaderReplacementCheckTest, AMaterialShaderMayChangeItsDrawBlockAndTexturesButNotItsVertexInput) {
        const PipelineDesc desc = Renderer3D::MakeSkinnedShadowedLitPipelineDesc();
        CompiledShader previous = MakeFitting(desc, 1);
        previous.reflection.drawConstantsSize = 16;
        CompiledShader grown = previous;
        grown.reflection.drawConstantsSize = 32;
        grown.reflection.textureSlots = 2;
        CompiledShader unfed = previous;
        unfed.reflection.vertexLocations.push_back(kUnknownLocation);

        EXPECT_FALSE(FindShaderReplacementRefusal("GameRimSkinnedShadowed"_intern, previous, grown));
        EXPECT_TRUE(FindShaderReplacementRefusal("GameRimSkinnedShadowed"_intern, previous, unfed));
    }

    TEST(ShaderReplacementCheckTest, ASurfaceShaderMayTakeUpTheLocalLightsOfTheFrameBlockOrLeaveThemOut) {
        const CompiledShader whole = MakeFitting(Renderer3D::MakeInstancedLitPipelineDesc(), 1);
        CompiledShader without = whole;
        without.reflection.frameConstantsSize = sizeof(FrameConstants);
        // The block of a shadowed member, which this one is not
        CompiledShader shadowed = whole;
        shadowed.reflection.frameConstantsSize = sizeof(ShadowedFrameConstants);

        EXPECT_FALSE(FindShaderReplacementRefusal("GameMoss"_intern, without, whole));
        EXPECT_FALSE(FindShaderReplacementRefusal("GameMoss"_intern, whole, without));
        EXPECT_TRUE(FindShaderReplacementRefusal("GameMoss"_intern, without, shadowed));
    }

    TEST(ShaderReplacementCheckTest, ASpriteShaderKeepsItsFrameBlockAndVertexInputAndMayChangeTheMaterialsOwn) {
        const CompiledShader previous = MakeFitting(GpuPainter2D::MakeSpritePipelineDesc("GameSprite"_intern, BlendMode::Alpha, kConstantsAlignment), 1);
        CompiledShader grown = previous;
        grown.reflection.drawConstantsSize += kConstantsAlignment;
        grown.reflection.textureSlots = 2;
        CompiledShader unfed = previous;
        unfed.reflection.vertexLocations.push_back(kUnknownLocation);
        CompiledShader reframed = previous;
        reframed.reflection.frameConstantsSize += kConstantsAlignment;

        EXPECT_FALSE(FindShaderReplacementRefusal("GameSprite"_intern, previous, grown));
        EXPECT_TRUE(FindShaderReplacementRefusal("GameSprite"_intern, previous, unfed));
        EXPECT_TRUE(FindShaderReplacementRefusal("GameSprite"_intern, previous, reframed));
    }

    TEST(ShaderReplacementCheckTest, AShaderThatFitsNoDescriptionIsAGamesOwn) {
        CompiledShader previous = MakeFitting(GpuPainter2D::MakePipelineDesc(BlendMode::Alpha), 1);
        previous.reflection.frameConstantsSize = kConstantsAlignment;
        CompiledShader next = previous;
        next.reflection.frameConstantsSize += kConstantsAlignment;

        EXPECT_FALSE(FindShaderReplacementRefusal("GameOverlay"_intern, previous, next));
    }

}  // namespace BECore::Tests
