#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <WebGl/WebGlTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 8;

    }  // namespace

    // A shader that spirv-cross translated into something the browser does not compile or link shows only here
    TEST(WebGlShaderTest, EveryShaderOfTheBuildGetsAPipeline) {
        WithWebGlBackend(kSide, kSide, [](WebGlRendererBackend& backend) {
            IGpuDevice* device = backend.GetGpuDevice();
            ASSERT_NE(device, nullptr);
            for (const PipelineDesc& desc :
                 {GpuPainter2D::MakePipelineDesc(BlendMode::Alpha), Renderer3D::MakeLitPipelineDesc(), Renderer3D::MakeShadowedLitPipelineDesc(), Renderer3D::MakeShadowDepthPipelineDesc(),
                  Renderer3D::MakeInstancedLitPipelineDesc(), Renderer3D::MakeInstancedShadowedLitPipelineDesc(), Renderer3D::MakeInstancedShadowDepthPipelineDesc(),
                  Renderer3D::MakeInstancedSurfaceLitPipelineDesc(), Renderer3D::MakeInstancedSurfaceShadowedLitPipelineDesc(), Renderer3D::MakeSkinnedLitPipelineDesc(),
                  Renderer3D::MakeSkinnedShadowedLitPipelineDesc(), Renderer3D::MakeSkinnedShadowDepthPipelineDesc(), Renderer3D::MakeSkinnedFadeLitPipelineDesc(),
                  Renderer3D::MakeSkinnedShadowedFadeLitPipelineDesc(), Renderer3D::MakeInstancedFadeLitPipelineDesc(), Renderer3D::MakeInstancedShadowedFadeLitPipelineDesc(),
                  Renderer3D::MakeInstancedFadeShadowDepthPipelineDesc()}) {
                SCOPED_TRACE(desc.shader.CStr());
                const std::expected<IntrusivePtr<IGpuPipeline>, String> pipeline = device->CreatePipeline(desc);
                EXPECT_TRUE(pipeline.has_value()) << pipeline.error().c_str();
            }
        });
    }

    // A page without a cook, or a game that names a shader no layer has, gets a refusal that names the missing form, not a crash in GL
    TEST(WebGlShaderTest, AShaderNoLayerHasIsRefusedAndNamed) {
        WithWebGlBackend(kSide, kSide, [](WebGlRendererBackend& backend) {
            IGpuDevice* device = backend.GetGpuDevice();
            ASSERT_NE(device, nullptr);
            PipelineDesc desc = GpuPainter2D::MakePipelineDesc(BlendMode::Alpha);
            desc.shader = "NoLayerHasThis"_intern;

            const std::expected<IntrusivePtr<IGpuPipeline>, String> pipeline = device->CreatePipeline(desc);

            ASSERT_FALSE(pipeline.has_value());
            EXPECT_NE(pipeline.error().find("'NoLayerHasThis'"), String::npos) << pipeline.error().c_str();
            EXPECT_NE(pipeline.error().find("no GlslEs program"), String::npos) << pipeline.error().c_str();
        });
    }

}  // namespace BECore::Tests
