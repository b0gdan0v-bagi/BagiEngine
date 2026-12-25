#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Renderer/Shader/WgslProgram.h>
#include <WebGpu/WebGpuTestSupport.h>

// The shaders of the cook in the browser, which checks WGSL as slangc does not

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 8;

        /// A module the browser cannot compile is an error of the device, which names @p shader by its label
        void MakeModule(WebGpuRendererBackend& backend, ShaderId shader, StringView source) {
            WGPUShaderSourceWGSL code = WGPU_SHADER_SOURCE_WGSL_INIT;
            code.code = ToWebGpu(source);
            WGPUShaderModuleDescriptor descriptor = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
            descriptor.nextInChain = &code.chain;
            descriptor.label = ToWebGpu(shader.ToStringView());
            const WebGpuShaderModulePtr made(wgpuDeviceCreateShaderModule(backend.GetDevice(), &descriptor));
        }

    }  // namespace

    // Also the shaders no case draws yet or at all, among them those that take derivatives, which WGSL allows in uniform control flow alone
    TEST(WebGpuShaderTest, TheBrowserTakesTheModulesOfEveryShaderOfTheCook) {
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
            ShaderLibrary& library = CoreManager::GetShaderLibrary();
            const Vector<ShaderId> names = library.GetNames();
            ASSERT_FALSE(names.empty());
            for (const ShaderId name : names) {
                SCOPED_TRACE(name.CStr());
                const Optional<WgslProgram> program = FindWgslProgram(library, name);
                ASSERT_TRUE(program.has_value());
                MakeModule(backend, name, program->vertex);
                if (!program->fragment.empty()) {
                    MakeModule(backend, name, program->fragment);
                }
            }
        });
    }

    // A module the browser takes may still not match the layout a pipeline is made with, which the device reports
    TEST(WebGpuShaderTest, EveryShaderOfTheRendererGetsAPipeline) {
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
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

    TEST(WebGpuShaderTest, AShaderNoLayerHasIsRefusedAndNamed) {
        WithWebGpuBackend(kSide, kSide, [](WebGpuRendererBackend& backend) {
            IGpuDevice* device = backend.GetGpuDevice();
            ASSERT_NE(device, nullptr);
            PipelineDesc desc = GpuPainter2D::MakePipelineDesc(BlendMode::Alpha);
            desc.shader = "NoLayerHasThis"_intern;

            const std::expected<IntrusivePtr<IGpuPipeline>, String> pipeline = device->CreatePipeline(desc);

            ASSERT_FALSE(pipeline.has_value());
            EXPECT_NE(pipeline.error().find("'NoLayerHasThis'"), String::npos) << pipeline.error().c_str();
            EXPECT_NE(pipeline.error().find("no Wgsl program"), String::npos) << pipeline.error().c_str();
        });
    }

}  // namespace BECore::Tests
