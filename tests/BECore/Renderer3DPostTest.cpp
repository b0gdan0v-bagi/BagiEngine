#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/MotionBlur.h>
#include <BECore/Renderer/Render3D/PostChain.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOutputWidth = 320;
        constexpr uint32_t kOutputHeight = 200;
        constexpr uint32_t kShadowResolution = 64;
        constexpr float kShadowRadius = 10.0f;

        /// A recording renderer with a device, and a scene of one lit cube
        struct PostFixture {
            PostFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Identity()});
            }

            std::expected<void, String> Render(PassLoadOp loadOp = PassLoadOp::Load) {
                PassDesc base;
                base.colorLoadOp = loadOp;
                base.clearColor = Color{10, 20, 30, 255};
                return renderer3D.Render(renderer, scene, base);
            }

            /// The kinds of the recorded commands that open, end or draw: the shape of the frame
            Vector<GpuCommandKind> Shape() const {
                Vector<GpuCommandKind> kinds;
                for (const GpuCommand& command : device->commands) {
                    if (command.kind == GpuCommandKind::BeginPass || command.kind == GpuCommandKind::EndPass || command.kind == GpuCommandKind::DrawIndexed) {
                        kinds.push_back(command.kind);
                    }
                }
                return kinds;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            Scene3D scene;
            Renderer3D renderer3D;
        };

        PostSettings Settings(Tonemap tonemap, float exposure = 1.0f) {
            return PostSettings{tonemap, exposure};
        }

        PostSettings WithBloom(Tonemap tonemap, float strength = 1.0f) {
            PostSettings settings = Settings(tonemap);
            settings.bloom.strength = strength;
            return settings;
        }

        PostSettings WithLdr(Tonemap tonemap, bool fxaa, float vignetteStrength) {
            PostSettings settings = Settings(tonemap);
            settings.ldr.fxaa = fxaa;
            settings.ldr.vignette.strength = vignetteStrength;
            return settings;
        }

        PostSettings WithMotionBlur(Tonemap tonemap, float strength = 1.0f) {
            PostSettings settings = Settings(tonemap);
            settings.motionBlur.strength = strength;
            return settings;
        }

        /// Records one picture alone, so that the commands and draws are those of it
        void RenderAlone(PostFixture& f) {
            f.device->commands.clear();
            f.device->draws.clear();
            const std::expected<void, String> drawn = f.Render();
            EXPECT_TRUE(drawn.has_value()) << (drawn ? "" : drawn.error().c_str());
            EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        }

        /// The draw of @p shader of the picture recorded, or null
        const RecordedDraw* FindDraw(const PostFixture& f, PoolString shader) {
            for (const RecordedDraw& draw : f.device->draws) {
                if (draw.pipeline->GetDesc().shader == shader) {
                    return &draw;
                }
            }
            return nullptr;
        }

        const Vector<GpuCommandKind> kPlainShape{GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass};
        const Vector<GpuCommandKind> kScaledShape{GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass,
                                                  GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass};

    }  // namespace

    TEST(Renderer3DPostTest, WithoutATonemapThePassIsTheStraightOneAndNoTargetIsMade) {
        PostFixture f;
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.Shape(), kPlainShape);
        const PassDesc& pass = f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass;
        EXPECT_EQ(pass.target, nullptr);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().colorFormat, ColorFormat::Output);
    }

    TEST(Renderer3DPostTest, ATonemapDrawsTheLitPassIntoTheFloatTargetAndThenTonemapsOverTheOutput) {
        PostFixture f;
        f.scene.post = Settings(Tonemap::Aces, 2.0f);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        const Vector<GpuCommandKind> expected{GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass,
                                              GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass};
        EXPECT_EQ(f.Shape(), expected);
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        const PassDesc& lit = passes[0]->pass;
        const PassDesc& tonemap = passes[1]->pass;
        ASSERT_NE(lit.target, nullptr);
        EXPECT_EQ(lit.target->GetColorFormat(), ColorFormat::Rgba16Float);
        EXPECT_EQ(lit.target->GetWidth(), kOutputWidth);
        EXPECT_EQ(lit.target->GetHeight(), kOutputHeight);
        ASSERT_TRUE(lit.depth.has_value());
        EXPECT_EQ(lit.depth->texture->GetWidth(), kOutputWidth);
        EXPECT_EQ(tonemap.target, nullptr);
        EXPECT_FALSE(tonemap.depth.has_value());

        ASSERT_EQ(f.device->draws.size(), 2u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().colorFormat, ColorFormat::Rgba16Float);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().shader, ShaderIds::lit3DInstanced);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::tonemapAces);
        EXPECT_EQ(f.device->draws[1].targetTextures[0], lit.target);
        EXPECT_EQ(f.device->draws[1].ConstantsAs<TonemapConstants>(ConstantsSlot::Frame).exposure, 2.0f);
    }

    TEST(Renderer3DPostTest, TheFloatTargetStartsWithTheCallersClearColorOrWithWhatTheOutputStartsWith) {
        PostFixture f;
        f.scene.post = Settings(Tonemap::Agx);
        ASSERT_TRUE(f.Render(PassLoadOp::Clear).has_value());
        const PassDesc& cleared = f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass;
        EXPECT_EQ(cleared.colorLoadOp, PassLoadOp::Clear);
        EXPECT_EQ(cleared.clearColor.b, 30);

        f.device->commands.clear();
        ASSERT_TRUE(f.Render(PassLoadOp::Load).has_value());
        const PassDesc& loaded = f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass;
        EXPECT_EQ(loaded.colorLoadOp, PassLoadOp::Clear);
        EXPECT_EQ(loaded.clearColor.b, f.renderer.GetOutputClearColor().b);
        EXPECT_NE(loaded.clearColor.b, 30);
    }

    TEST(Renderer3DPostTest, AShadowMapComesFirstAndTheTonemapLast) {
        PostFixture f;
        f.scene.light.direction = Vec3{-1.0f, -2.0f, -2.0f};
        f.scene.light.shadow = DirectionalShadow{.radius = kShadowRadius, .resolution = kShadowResolution};
        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 3u);
        EXPECT_FALSE(passes[0]->pass.colorAttachment);
        EXPECT_EQ(passes[1]->pass.target->GetColorFormat(), ColorFormat::Rgba16Float);
        EXPECT_EQ(passes[2]->pass.target, nullptr);
        ASSERT_EQ(f.device->draws.size(), 3u);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::lit3DShadowedInstanced);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().colorFormat, ColorFormat::Rgba16Float);
    }

    TEST(Renderer3DPostTest, ADeviceWithoutTheFloatFormatDrawsTheStraightPassAndSaysWhyOnce) {
        PostFixture f;
        f.device->supportsRgba16Float = false;
        f.scene.post = Settings(Tonemap::Aces);
        LogRecorder log;

        ASSERT_TRUE(f.Render().has_value());
        ASSERT_TRUE(f.Render().has_value());

        const Vector<GpuCommandKind> twice{GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass,
                                           GpuCommandKind::BeginPass, GpuCommandKind::DrawIndexed, GpuCommandKind::EndPass};
        EXPECT_EQ(f.Shape(), twice);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().colorFormat, ColorFormat::Output);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Renderer3D", "tonemap"}), 1u);
    }

    TEST(Renderer3DPostTest, AnExposureThatIsNotPositiveIsTheStraightPass) {
        PostFixture f;
        f.scene.post = Settings(Tonemap::Aces, 0.0f);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.Shape(), kPlainShape);
    }

    TEST(Renderer3DPostTest, SwitchingTheTonemapOnAndOffRemakesNothingTheRendererHas) {
        PostFixture f;
        ASSERT_TRUE(f.Render().has_value());
        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());
        const uint32_t made = f.device->pipelinesCreated;
        f.scene.post = Settings(Tonemap::None);
        ASSERT_TRUE(f.Render().has_value());
        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(made, 3u);  // the lit pipeline of each format and the tonemap
        EXPECT_EQ(f.device->pipelinesCreated, made);
    }

    TEST(Renderer3DPostTest, ASceneWithoutAMeshRecordsNothingWhateverItsTonemap) {
        PostFixture f;
        f.scene.instances[0].mesh = nullptr;
        f.scene.post = Settings(Tonemap::Aces);

        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->commands.empty());
        EXPECT_EQ(f.device->pipelinesCreated, 0u);
    }

    TEST(Renderer3DPostTest, AResizeOfTheOutputMakesTheTargetAgain) {
        PostFixture f;
        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());
        f.renderer.width = static_cast<float>(kOutputWidth * 2);
        f.device->commands.clear();
        ASSERT_TRUE(f.Render().has_value());

        const PassDesc& lit = f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass;
        EXPECT_EQ(lit.target->GetWidth(), kOutputWidth * 2);
        EXPECT_EQ(f.device->CommandsOf(GpuCommandKind::BeginPass)[1]->pass.target, nullptr);
    }

    TEST(Renderer3DPostTest, ABloomIsTheLitPassTenBloomPassesAndTheTonemapAndTheMergeAddsIntoTheLitTarget) {
        PostFixture f;
        f.scene.post = WithBloom(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 12u);
        const IRenderTarget* const hdr = passes[0]->pass.target;
        ASSERT_NE(hdr, nullptr);
        EXPECT_EQ(hdr->GetColorFormat(), ColorFormat::Rgba16Float);
        EXPECT_EQ(hdr->GetWidth(), kOutputWidth);
        EXPECT_EQ(passes[10]->pass.target, hdr);
        EXPECT_EQ(passes[10]->pass.colorLoadOp, PassLoadOp::Load);
        EXPECT_EQ(passes[11]->pass.target, nullptr);

        ASSERT_EQ(f.device->draws.size(), 12u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().shader, ShaderIds::lit3DInstanced);
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::bloomThreshold);
        EXPECT_EQ(f.device->draws[1].targetTextures[0], hdr);
        EXPECT_EQ(f.device->draws[10].pipeline->GetDesc().shader, ShaderIds::bloomUpsample);
        EXPECT_EQ(f.device->draws[11].pipeline->GetDesc().shader, ShaderIds::tonemapAces);
        EXPECT_EQ(f.device->draws[11].targetTextures[0], hdr);
    }

    TEST(Renderer3DPostTest, ADeviceWithoutTheFloatFormatDrawsThePlainListWhateverTheBloom) {
        PostFixture f;
        f.device->supportsRgba16Float = false;
        f.scene.post = WithBloom(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.Shape(), kPlainShape);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
    }

    TEST(Renderer3DPostTest, ABloomWithNoTonemapIsTheStraightPassAndMakesNoBloomPipeline) {
        PostFixture f;
        f.scene.post = WithBloom(Tonemap::None);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.Shape(), kPlainShape);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
        EXPECT_EQ(f.renderer.colorTargetsMade, 0u);
    }

    TEST(Renderer3DPostTest, SwitchingTheBloomOnAndOffRemakesNoPipelineAndOffFreesTheLevelTargets) {
        PostFixture f;
        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());
        f.scene.post = WithBloom(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());
        const uint32_t pipelines = f.device->pipelinesCreated;
        const uint32_t targets = f.renderer.colorTargetsMade;
        EXPECT_EQ(pipelines, 5u);  // the lit pipeline of the float format, the tonemap and the three of the bloom
        EXPECT_GT(targets, 1u);

        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());
        f.device->commands.clear();
        ASSERT_TRUE(f.Render().has_value());
        EXPECT_EQ(f.Shape().size(), 6u);

        f.scene.post = WithBloom(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());
        EXPECT_EQ(f.device->pipelinesCreated, pipelines);
        EXPECT_EQ(f.renderer.colorTargetsMade, 2 * targets - 1);  // the level targets are made again, the HDR target is kept
    }

    TEST(Renderer3DPostTest, ATonemapBloomGradeAndFxaaAreTheLitPassTheBloomPassesTheTonemapTheGradeAndFxaaOverTheOutput) {
        PostFixture f;
        f.scene.post = WithLdr(Tonemap::Aces, true, 0.5f);
        f.scene.post.bloom.strength = 1.0f;
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 14u);
        const IRenderTarget* const hdr = passes[0]->pass.target;
        ASSERT_NE(hdr, nullptr);
        EXPECT_EQ(hdr->GetColorFormat(), ColorFormat::Rgba16Float);
        const IRenderTarget* const tonemapped = passes[11]->pass.target;
        const IRenderTarget* const graded = passes[12]->pass.target;
        ASSERT_NE(tonemapped, nullptr);
        ASSERT_NE(graded, nullptr);
        EXPECT_EQ(tonemapped->GetColorFormat(), ColorFormat::Output);
        EXPECT_EQ(graded->GetColorFormat(), ColorFormat::Output);
        EXPECT_NE(tonemapped, graded);
        EXPECT_EQ(passes[13]->pass.target, nullptr);

        ASSERT_EQ(f.device->draws.size(), 14u);
        EXPECT_EQ(f.device->draws[0].pipeline->GetDesc().shader, ShaderIds::lit3DInstanced);
        EXPECT_EQ(f.device->draws[11].pipeline->GetDesc().shader, ShaderIds::tonemapAces);
        EXPECT_EQ(f.device->draws[11].targetTextures[0], hdr);
        EXPECT_EQ(f.device->draws[12].pipeline->GetDesc().shader, ShaderIds::colorGradeVignette);
        EXPECT_EQ(f.device->draws[12].targetTextures[0], tonemapped);
        EXPECT_EQ(f.device->draws[13].pipeline->GetDesc().shader, ShaderIds::fxaa);
        EXPECT_EQ(f.device->draws[13].targetTextures[0], graded);
    }

    TEST(Renderer3DPostTest, FxaaAloneKeepsTheLitTargetAndEndsOnTheOutputAndTheOutputsClearColorIsTheLastPassesNotTheTonemaps) {
        PostFixture f;
        f.scene.post = WithLdr(Tonemap::Agx, true, 0.0f);
        ASSERT_TRUE(f.Render(PassLoadOp::Clear).has_value());

        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 3u);
        EXPECT_EQ(passes[0]->pass.target->GetColorFormat(), ColorFormat::Rgba16Float);
        EXPECT_EQ(passes[1]->pass.target->GetColorFormat(), ColorFormat::Output);
        EXPECT_EQ(passes[1]->pass.clearColor.b, 0);
        EXPECT_EQ(passes[2]->pass.target, nullptr);
        EXPECT_EQ(passes[2]->pass.clearColor.b, 30);
    }

    TEST(Renderer3DPostTest, ADeviceWithoutTheFloatFormatDrawsThePlainListWhateverTheLdrSteps) {
        PostFixture f;
        f.device->supportsRgba16Float = false;
        f.scene.post = WithLdr(Tonemap::Aces, true, 0.5f);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.Shape(), kPlainShape);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
        EXPECT_EQ(f.renderer.colorTargetsMade, 0u);
    }

    TEST(Renderer3DPostTest, LdrStepsWithNoTonemapAreTheStraightPassAndMakeNeitherPipelineNorTarget) {
        PostFixture f;
        f.scene.post = WithLdr(Tonemap::None, true, 0.5f);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.Shape(), kPlainShape);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
        EXPECT_EQ(f.renderer.colorTargetsMade, 0u);
    }

    TEST(Renderer3DPostTest, AnOutputTargetTheRendererRefusesGivesTheTonemapAloneAndOneWarning) {
        PostFixture f;
        f.renderer.colorTargetLimit = 1;  // the float target only
        f.scene.post = WithLdr(Tonemap::Aces, true, 0.0f);
        LogRecorder log;

        ASSERT_TRUE(f.Render().has_value());
        ASSERT_TRUE(f.Render().has_value());

        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 4u);
        EXPECT_EQ(passes[1]->pass.target, nullptr);
        EXPECT_EQ(passes[3]->pass.target, nullptr);
        EXPECT_TRUE(f.device->errors.empty());
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"PostChain", "LDR"}), 1u);
    }

    TEST(Renderer3DPostTest, SwitchingTheLdrStepsOnAndOffRemakesNoPipelineTheRendererHas) {
        PostFixture f;
        f.scene.post = WithLdr(Tonemap::Aces, true, 0.5f);
        ASSERT_TRUE(f.Render().has_value());
        const uint32_t pipelines = f.device->pipelinesCreated;
        EXPECT_EQ(pipelines, 4u);  // the lit pipeline of the float format, the tonemap, the vignette grade and FXAA
        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());
        f.scene.post = WithLdr(Tonemap::Aces, true, 0.5f);
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.device->pipelinesCreated, pipelines);
        EXPECT_TRUE(f.device->errors.empty());
    }

    TEST(Renderer3DPostTest, WithoutAViewTheLitPassDepthIsNotRead) {
        PostFixture f;
        f.scene.light.direction = Vec3{-1.0f, -2.0f, -2.0f};
        f.scene.light.shadow = DirectionalShadow{.radius = kShadowRadius, .resolution = kShadowResolution};
        f.scene.post = Settings(Tonemap::Aces);
        ASSERT_TRUE(f.Render().has_value());

        const auto depthBinds = f.device->CommandsOf(GpuCommandKind::SetDepthTexture);
        ASSERT_EQ(depthBinds.size(), 1u);  // the shadow map
        EXPECT_EQ(depthBinds[0]->depthTexture->GetWidth(), kShadowResolution);
        EXPECT_EQ(f.device->pipelinesCreated, 3u);  // the shadow map's, the lit one and the tonemap
    }

    TEST(Renderer3DPostTest, AViewOfTheDepthIsTheOnlyPassAfterTheLitOneAndReadsItsDepthWithTheCameraProjection) {
        PostFixture f;
        f.scene.camera.nearPlane = 0.5f;
        f.scene.camera.farPlane = 40.0f;
        f.scene.camera.fovYRadians = 1.0f;
        f.scene.post = WithLdr(Tonemap::Aces, true, 0.5f);
        f.scene.post.bloom.strength = 1.0f;
        f.scene.post.view = PostView::Normals;
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 2u);
        ASSERT_TRUE(passes[0]->pass.depth.has_value());
        EXPECT_EQ(passes[1]->pass.target, nullptr);
        EXPECT_FALSE(passes[1]->pass.depth.has_value());
        EXPECT_EQ(f.renderer.colorTargetsMade, 1u);  // the float target alone: no level of the bloom, no LDR target
        EXPECT_EQ(f.device->pipelinesCreated, 3u);   // the lit one, the tonemap and the view

        ASSERT_EQ(f.device->draws.size(), 2u);
        const RecordedDraw& view = f.device->draws[1];
        EXPECT_EQ(view.pipeline->GetDesc().shader, ShaderIds::sceneNormalView);
        EXPECT_EQ(view.depthTextures[0], passes[0]->pass.depth->texture);
        const SceneDepthConstants constants = view.ConstantsAs<SceneDepthConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(constants.nearPlane, 0.5f);
        EXPECT_EQ(constants.farPlane, 40.0f);
        EXPECT_FLOAT_EQ(constants.tanHalfFovY, std::tan(0.5f));
        EXPECT_FLOAT_EQ(constants.aspect, static_cast<float>(kOutputWidth) / static_cast<float>(kOutputHeight));
        EXPECT_FLOAT_EQ(constants.texelSize.x, 1.0f / static_cast<float>(kOutputWidth));
        EXPECT_FLOAT_EQ(constants.texelSize.y, 1.0f / static_cast<float>(kOutputHeight));
    }

    TEST(Renderer3DPostTest, AViewWithNoTonemapIsTheStraightPass) {
        PostFixture f;
        f.scene.post.view = PostView::Depth;
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.Shape(), kPlainShape);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
        EXPECT_EQ(f.renderer.colorTargetsMade, 0u);
    }

    TEST(Renderer3DPostTest, AViewPipelineTheDeviceRefusesGivesThePictureWithItsStepsAndOneWarning) {
        PostFixture f;
        f.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == PoolString(ShaderIds::sceneDepthView); };
        f.scene.post = WithLdr(Tonemap::Aces, true, 0.0f);
        f.scene.post.view = PostView::Depth;
        LogRecorder log;

        ASSERT_TRUE(f.Render().has_value());
        ASSERT_TRUE(f.Render().has_value());

        ASSERT_EQ(f.device->draws.size(), 6u);
        EXPECT_EQ(f.device->draws[4].pipeline->GetDesc().shader, ShaderIds::tonemapAces);
        EXPECT_EQ(f.device->draws[5].pipeline->GetDesc().shader, ShaderIds::fxaa);
        EXPECT_TRUE(f.device->errors.empty());
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"PostChain", "view"}), 1u);
    }

    TEST(Renderer3DPostTest, AWholeRenderScaleRecordsThePlainPassAndMakesNoTarget) {
        PostFixture f;
        f.scene.renderScale = 1.0f;
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.Shape(), kPlainShape);
        EXPECT_EQ(f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass.colorLoadOp, PassLoadOp::Load);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
        EXPECT_EQ(f.renderer.colorTargetsMade, 0u);
    }

    TEST(Renderer3DPostTest, AScaledPictureIsTheLitPassIntoASmallerTargetAndOnePassOverTheOutput) {
        PostFixture f;
        f.scene.renderScale = 0.5f;
        ASSERT_TRUE(f.Render(PassLoadOp::Load).has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        EXPECT_EQ(f.Shape(), kScaledShape);
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        const PassDesc& lit = passes[0]->pass;
        const PassDesc& upscale = passes[1]->pass;
        ASSERT_NE(lit.target, nullptr);
        EXPECT_EQ(lit.target->GetColorFormat(), ColorFormat::Output);
        EXPECT_EQ(lit.target->GetWidth(), kOutputWidth / 2);
        EXPECT_EQ(lit.target->GetHeight(), kOutputHeight / 2);
        // The target holds nothing of the output, so it is cleared with what the frame starts with
        EXPECT_EQ(lit.colorLoadOp, PassLoadOp::Clear);
        EXPECT_EQ(lit.clearColor.b, f.renderer.GetOutputClearColor().b);
        ASSERT_TRUE(lit.depth.has_value());
        EXPECT_EQ(lit.depth->texture->GetWidth(), kOutputWidth / 2);
        EXPECT_EQ(lit.depth->texture->GetHeight(), kOutputHeight / 2);
        EXPECT_EQ(upscale.target, nullptr);
        EXPECT_FALSE(upscale.depth.has_value());

        ASSERT_EQ(f.device->draws.size(), 2u);
        const RecordedDraw& last = f.device->draws[1];
        EXPECT_EQ(last.pipeline->GetDesc().shader, ShaderIds::upscale);
        EXPECT_EQ(last.targetTextures[0], lit.target);
        EXPECT_EQ(last.viewport.w, static_cast<float>(kOutputWidth));
        EXPECT_EQ(last.viewport.h, static_cast<float>(kOutputHeight));
    }

    TEST(Renderer3DPostTest, AScaledPictureHasEveryTargetOfThePostChainAtTheScaledSizeAndTheUpscaleLast) {
        PostFixture f;
        f.scene.renderScale = 0.5f;
        f.scene.post = WithLdr(Tonemap::Aces, true, 0.0f);
        f.scene.post.bloom.strength = 1.0f;
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_TRUE(f.device->errors.empty()) << f.device->errors.front().c_str();
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), f.device->draws.size());
        ASSERT_GT(passes.size(), 3u);
        const IRenderTarget* const hdr = passes[0]->pass.target;
        ASSERT_NE(hdr, nullptr);
        EXPECT_EQ(hdr->GetWidth(), kOutputWidth / 2);
        for (size_t i = 0; i + 1 < passes.size(); ++i) {
            ASSERT_NE(passes[i]->pass.target, nullptr) << i;
            EXPECT_LE(passes[i]->pass.target->GetWidth(), kOutputWidth / 2) << i;
            EXPECT_LE(passes[i]->pass.target->GetHeight(), kOutputHeight / 2) << i;
        }
        const IRenderTarget* const finished = passes[passes.size() - 2]->pass.target;
        EXPECT_EQ(finished->GetWidth(), kOutputWidth / 2);
        EXPECT_EQ(finished->GetColorFormat(), ColorFormat::Output);
        EXPECT_EQ(passes.back()->pass.target, nullptr);
        EXPECT_EQ(f.device->draws.back().pipeline->GetDesc().shader, ShaderIds::upscale);
        EXPECT_EQ(f.device->draws.back().targetTextures[0], finished);
    }

    TEST(Renderer3DPostTest, AScaledPictureKeepsTheAspectOfTheOutputWhereItsSidesRoundUnevenly) {
        constexpr uint32_t kOddWidth = 321;
        constexpr uint32_t kOddHeight = 201;
        PostFixture f;
        f.renderer.width = static_cast<float>(kOddWidth);
        f.renderer.height = static_cast<float>(kOddHeight);
        f.scene.renderScale = 0.5f;
        ASSERT_TRUE(f.Render().has_value());

        const IRenderTarget* const target = f.device->CommandsOf(GpuCommandKind::BeginPass)[0]->pass.target;
        ASSERT_NE(target, nullptr);
        EXPECT_EQ(target->GetWidth(), 161u);
        EXPECT_EQ(target->GetHeight(), 101u);
        const FrameConstants frame = f.device->draws[0].ConstantsAs<FrameConstants>(ConstantsSlot::Frame);
        const Mat4 expected = Renderer3D::ViewProjection(f.scene.camera, static_cast<float>(kOddWidth) / static_cast<float>(kOddHeight));
        EXPECT_EQ(std::memcmp(&frame.viewProjection, &expected, sizeof(Mat4)), 0);
    }

    TEST(Renderer3DPostTest, TheSkyOfAScaledPictureCoversTheScaledSize) {
        PostFixture f;
        constexpr uint32_t kEnvironmentWidth = 2;
        constexpr uint32_t kEnvironmentHeight = 1;
        const Vector<uint16_t> texels(size_t{kEnvironmentWidth} * kEnvironmentHeight * kHdrImageComponents, 0);
        Environment3D environment;
        environment.specular = f.renderer.CreateHdrTexture({kEnvironmentWidth, kEnvironmentHeight, 1, texels});
        environment.levelCount = 1;
        environment.showSky = true;
        f.scene.environment = environment;
        f.scene.renderScale = 0.5f;
        ASSERT_TRUE(f.Render().has_value());

        const RecordedDraw& sky = f.device->draws[0];
        ASSERT_EQ(sky.pipeline->GetDesc().shader, ShaderIds::sky);
        EXPECT_EQ(sky.viewport.w, static_cast<float>(kOutputWidth / 2));
        EXPECT_EQ(sky.viewport.h, static_cast<float>(kOutputHeight / 2));
    }

    TEST(Renderer3DPostTest, TheUpscaleWritesTheTargetTheCallerNamedOverItsWholeSize) {
        PostFixture f;
        f.scene.renderScale = 0.5f;
        const IntrusivePtr<IRenderTarget> own = f.renderer.CreateColorTarget(64, 32, ColorFormat::Output);
        PassDesc base;
        base.target = own.Get();
        ASSERT_TRUE(f.renderer3D.Render(f.renderer, f.scene, base).has_value());

        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 2u);
        EXPECT_EQ(passes[0]->pass.target->GetWidth(), 32u);
        EXPECT_EQ(passes[0]->pass.target->GetHeight(), 16u);
        EXPECT_EQ(passes[1]->pass.target, own.Get());
        EXPECT_EQ(f.device->draws[1].viewport.w, 64.0f);
        EXPECT_EQ(f.device->draws[1].viewport.h, 32.0f);
    }

    TEST(Renderer3DPostTest, ARenderScaleThatIsNoShareIsTheWholeSize) {
        for (const float scale : {0.0f, -0.5f, 1.5f, std::numeric_limits<float>::quiet_NaN()}) {
            PostFixture f;
            f.scene.renderScale = scale;
            ASSERT_TRUE(f.Render().has_value()) << scale;

            EXPECT_EQ(f.Shape(), kPlainShape) << scale;
            EXPECT_EQ(f.renderer.colorTargetsMade, 0u) << scale;
        }
    }

    TEST(Renderer3DPostTest, BackToTheWholeSizeLetsTheSmallTargetGoAndRemakesNoPipeline) {
        PostFixture f;
        f.scene.renderScale = 0.5f;
        ASSERT_TRUE(f.Render().has_value());
        f.scene.renderScale = 1.0f;
        ASSERT_TRUE(f.Render().has_value());
        const uint32_t pipelines = f.device->pipelinesCreated;
        f.device->commands.clear();
        ASSERT_TRUE(f.Render().has_value());
        EXPECT_EQ(f.Shape(), kPlainShape);

        f.scene.renderScale = 0.5f;
        ASSERT_TRUE(f.Render().has_value());
        EXPECT_EQ(f.device->pipelinesCreated, pipelines);
        EXPECT_EQ(f.renderer.colorTargetsMade, 2u);
        ASSERT_TRUE(f.Render().has_value());
        EXPECT_EQ(f.renderer.colorTargetsMade, 2u);
    }

    TEST(Renderer3DPostTest, AnUpscaleTargetTheRendererRefusesGivesTheWholeSizeAndOneWarning) {
        PostFixture f;
        f.renderer.colorTargetLimit = 0;
        f.scene.renderScale = 0.5f;
        LogRecorder log;

        ASSERT_TRUE(f.Render().has_value());
        ASSERT_TRUE(f.Render().has_value());

        EXPECT_EQ(f.Shape(), kScaledShape);  // two plain passes have the shape of one scaled frame
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        EXPECT_EQ(passes[0]->pass.target, nullptr);
        EXPECT_EQ(passes[1]->pass.target, nullptr);
        EXPECT_EQ(passes[0]->pass.depth->texture->GetWidth(), kOutputWidth);
        EXPECT_TRUE(f.device->errors.empty());
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Renderer3D", "render scale"}), 1u);
    }

    TEST(Renderer3DPostTest, TheMotionBlurAsksForTheMotionVectorsAndNeitherJittersNorKeepsTheDepth) {
        PostFixture f;
        f.scene.post = Settings(Tonemap::Aces);
        RenderAlone(f);
        const Mat4 viewProjection = f.device->draws[0].ConstantsAs<FrameConstants>(ConstantsSlot::Frame).viewProjection;
        const uint32_t depths = f.device->depthTexturesCreated;

        f.scene.post = WithMotionBlur(Tonemap::Aces);
        RenderAlone(f);

        ASSERT_EQ(f.device->draws.size(), 7u);  // the lit pass, the camera's motion, the four of the blur, the tonemap
        EXPECT_EQ(f.device->draws[1].pipeline->GetDesc().shader, ShaderIds::cameraMotion);
        EXPECT_EQ(f.device->draws[2].pipeline->GetDesc().shader, ShaderIds::motionBlurTileX);
        EXPECT_EQ(f.device->draws[5].pipeline->GetDesc().shader, ShaderIds::motionBlurGather);
        EXPECT_EQ(f.device->draws[6].targetTextures[0], f.device->CommandsOf(GpuCommandKind::BeginPass)[5]->pass.target);
        const Mat4 drawnWith = f.device->draws[0].ConstantsAs<FrameConstants>(ConstantsSlot::Frame).viewProjection;
        for (size_t row = 0; row < Mat4::kDimension; ++row) {
            for (size_t column = 0; column < Mat4::kDimension; ++column) {
                EXPECT_EQ(drawnWith(row, column), viewProjection(row, column));
            }
        }
        EXPECT_EQ(f.device->depthTexturesCreated, depths);
    }

    TEST(Renderer3DPostTest, TheStreakGoesByTheTimeBetweenTheMomentsAndARepeatedOneKeepsIt) {
        PostFixture f;
        f.scene.post = WithMotionBlur(Tonemap::Aces);
        const auto pixelsPerMotion = [&f](uint64_t key, Optional<double> seconds) {
            f.scene.temporal.frame = key;
            f.scene.temporal.seconds = seconds;
            RenderAlone(f);
            return Require(FindDraw(f, ShaderIds::motionBlurGather)).ConstantsAs<MotionBlurConstants>(ConstantsSlot::Frame).motionToPixels.x;
        };
        const auto expected = [&f](float interval) { return MakeMotionBlurShutter(f.scene.post.motionBlur, kOutputWidth, kOutputHeight, interval).motionToPixels.x; };

        pixelsPerMotion(1, 10.0);
        EXPECT_FLOAT_EQ(pixelsPerMotion(2, 10.125), expected(0.125f));
        EXPECT_FLOAT_EQ(pixelsPerMotion(2, 11.0), expected(0.125f));
        EXPECT_FLOAT_EQ(pixelsPerMotion(3, 10.15625), expected(0.03125f));
        EXPECT_FLOAT_EQ(pixelsPerMotion(4, std::nullopt), expected(kMotionBlurReferenceInterval));
    }

    TEST(Renderer3DPostTest, AMotionBlurThatIsOffRecordsTheCommandsWithoutItAndMakesNothing) {
        PostFixture f;
        f.scene.post = Settings(Tonemap::Aces);
        RenderAlone(f);
        const Vector<GpuCommandKind> shape = f.Shape();
        const uint32_t targets = f.renderer.colorTargetsMade;
        const uint32_t pipelines = f.device->pipelinesCreated;

        f.scene.post = WithMotionBlur(Tonemap::Aces, 0.0f);
        f.scene.camera.position.x += 1.0f;
        RenderAlone(f);

        EXPECT_EQ(f.Shape(), shape);
        EXPECT_EQ(f.renderer.colorTargetsMade, targets);
        EXPECT_EQ(f.device->pipelinesCreated, pipelines);
    }

    TEST(Renderer3DPostTest, AFurtherMomentIsAskedForOnlyWhileTheBlurredPictureShowsAMovement) {
        PostFixture f;
        f.scene.post = WithMotionBlur(Tonemap::Aces);
        f.scene.instances[0].motionId = 1;
        RenderAlone(f);
        EXPECT_FALSE(f.renderer3D.NeedsTemporalFrames()) << "the first picture";

        f.scene.camera.position.x += 0.5f;
        RenderAlone(f);
        EXPECT_TRUE(f.renderer3D.NeedsTemporalFrames());
        RenderAlone(f);
        EXPECT_FALSE(f.renderer3D.NeedsTemporalFrames());

        f.scene.instances[0].model = Mat4::Translation({0.5f, 0.0f, 0.0f});
        RenderAlone(f);
        EXPECT_TRUE(f.renderer3D.NeedsTemporalFrames());

        f.scene.camera.position.x += 0.5f;
        f.scene.temporal.cut = 1;
        RenderAlone(f);
        EXPECT_FALSE(f.renderer3D.NeedsTemporalFrames()) << "a cut";

        f.scene.camera.position.x += 0.5f;
        f.scene.post.motionBlur.strength = 0.0f;
        f.scene.post.view = PostView::Motion;
        RenderAlone(f);
        EXPECT_FALSE(f.renderer3D.NeedsTemporalFrames()) << "a movement that is not blurred";
    }

    TEST(Renderer3DPostTest, ASteadyBlurredPictureAllocatesNothing) {
        PostFixture f;
        const IntrusivePtr<QuietFrameDevice> quiet = New<QuietFrameDevice>();
        f.renderer.SetGpuDevice(quiet);
        f.cube = Mesh::Create(*quiet, MakeUnitCube());
        f.scene.instances[0].mesh = f.cube.Get();
        f.scene.post = WithMotionBlur(Tonemap::Aces);
        uint64_t key = 0;
        const auto picture = [&f, &key] {
            f.scene.temporal.frame = ++key;
            f.scene.temporal.seconds = static_cast<double>(key) * 0.02;
            f.scene.camera.position.x += 0.01f;
            ASSERT_TRUE(f.Render().has_value());
        };
        for (int warm = 0; warm < 3; ++warm) {
            picture();
        }

        ExpectNoAllocations([&] {
            picture();
            picture();
        });
    }

}  // namespace BECore::Tests
