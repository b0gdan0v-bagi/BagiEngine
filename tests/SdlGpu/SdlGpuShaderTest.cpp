#include <BECore/Renderer/Shader/BackendShaderIds.h>
#include <CoreSdlGpu/SdlGpuFormats.h>
#include <CoreSdlGpu/SdlGpuImGuiPipeline.h>
#include <CoreSdlGpu/SdlGpuShaderTable.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 8;

        void ExpectSdlShader(SDL_GPUDevice& device, SdlGpuDriver driver, SdlGpuShaderStage stage, const SdlGpuShaderCode& code) {
            SDL_GPUShader* shader = CreateSdlGpuShader(device, driver, stage, code);
            ASSERT_NE(shader, nullptr) << SDL_GetError();
            SDL_ReleaseGPUShader(&device, shader);
        }

    }  // namespace

    TEST(SdlGpuShaderTest, EveryShaderOfTheBuildIsMadeOnEveryDriver) {
        ForEachSdlGpuBackend(kSide, kSide, [](SdlGpuRendererBackend& backend, SdlGpuDriver driver) {
            ASSERT_NE(backend.GetSdlDevice(), nullptr);
            for (const ShaderId id : {ShaderId(ShaderIds::lit3D),
                                      ShaderId(ShaderIds::lit3DShadowed),
                                      ShaderId(ShaderIds::shadowDepth3D),
                                      ShaderId(ShaderIds::draw2D),
                                      ShaderId(ShaderIds::lit3DInstanced),
                                      ShaderId(ShaderIds::lit3DShadowedInstanced),
                                      ShaderId(ShaderIds::shadowDepth3DInstanced),
                                      ShaderId(ShaderIds::shadowDepth3DCutoutInstanced),
                                      ShaderId(ShaderIds::shadowDepth3DWindInstanced),
                                      ShaderId(ShaderIds::lit3DSurfaceInstanced),
                                      ShaderId(ShaderIds::lit3DSurfaceShadowedInstanced),
                                      ShaderId(ShaderIds::lit3DSkinned),
                                      ShaderId(ShaderIds::lit3DSkinnedShadowed),
                                      ShaderId(ShaderIds::shadowDepth3DSkinned),
                                      ShaderId(ShaderIds::particle3D),
                                      ShaderId(ShaderIds::lit3DSkinnedFade),
                                      ShaderId(ShaderIds::lit3DSkinnedShadowedFade),
                                      ShaderId(ShaderIds::lit3DSurfaceFadeInstanced),
                                      ShaderId(ShaderIds::lit3DSurfaceShadowedFadeInstanced),
                                      ShaderId(ShaderIds::shadowDepth3DFadeInstanced)}) {
                SCOPED_TRACE(id.CStr());
                const Optional<SdlGpuShader> shader = FindSdlGpuShader(id, driver);
                ASSERT_TRUE(shader);
                ExpectSdlShader(*backend.GetSdlDevice(), driver, SdlGpuShaderStage::Vertex, shader->vertex);
                ExpectSdlShader(*backend.GetSdlDevice(), driver, SdlGpuShaderStage::Fragment, shader->fragment);
            }
            EXPECT_FALSE(FindSdlGpuShader("NoSuchShader"_intern, driver));
        });
    }

    TEST(SdlGpuShaderTest, TheContentShadersOfTheModuleHaveBothStagesOnEveryDriver) {
        ForEachSdlGpuBackend(kSide, kSide, [](SdlGpuRendererBackend&, SdlGpuDriver driver) {
            const bool metal = driver == SdlGpuDriver::Metal;
            for (const SdlGpuShaderStage stage : {SdlGpuShaderStage::Vertex, SdlGpuShaderStage::Fragment}) {
                const Optional<SdlGpuShaderCode> code = FindSdlGpuStage(BackendShaderIds::imGui, driver, stage);
                ASSERT_TRUE(code);
                EXPECT_FALSE(code->code.empty());
                EXPECT_STREQ(code->entryPoint, !metal ? "main" : (stage == SdlGpuShaderStage::Vertex ? "vsMain" : "fsMain"));
            }
            EXPECT_TRUE(FindSdlGpuStage(BackendShaderIds::emptyFragment, driver, SdlGpuShaderStage::Fragment));
            EXPECT_FALSE(FindSdlGpuStage("NoSuchShader"_intern, driver, SdlGpuShaderStage::Vertex));
            // A depth-only shader's stage the library has none of is no stage, not an empty one
            EXPECT_FALSE(FindSdlGpuStage(ShaderIds::shadowDepth3D, driver, SdlGpuShaderStage::Fragment));
        });
    }

    TEST(SdlGpuShaderTest, TheImGuiPipelineIsMadeOnEveryDriver) {
        ForEachSdlGpuBackend(kSide, kSide, [](SdlGpuRendererBackend& backend, SdlGpuDriver driver) {
            ASSERT_NE(backend.GetSdlDevice(), nullptr);
            // The back buffer's format, and the other order of channels a swapchain may have
            for (const SDL_GPUTextureFormat format : {kSdlGpuColorFormat, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB}) {
                SDL_GPUGraphicsPipeline* pipeline = CreateSdlGpuImGuiPipeline(*backend.GetSdlDevice(), driver, format);
                ASSERT_NE(pipeline, nullptr) << SDL_GetError();
                SDL_ReleaseGPUGraphicsPipeline(backend.GetSdlDevice(), pipeline);
            }
        });
    }

}  // namespace BECore::Tests
