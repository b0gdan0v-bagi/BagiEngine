#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/BloomChain.h>
#include <BECore/Renderer/Render3D/PostChain.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>
#include <Common/LogRecorder.h>
#include <Common/RecordedRenderTarget.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kWidth = 64;
        constexpr uint32_t kHeight = 48;

        struct Fixture {
            Fixture() {
                device = New<RecordingGpuDevice>();
                renderer.SetGpuDevice(device);
            }

            /// What Renderer3D does between Prepare() and Resolve(): a pass into the target
            void DrawIntoTarget() {
                PassDesc pass;
                pass.target = &chain.ColorTarget();
                device->BeginPass(pass);
                device->EndPass();
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            PostChain chain;
        };

        PostSettings Settings(Tonemap tonemap, float exposure = 1.0f) {
            return PostSettings{tonemap, exposure};
        }

        PostSettings WithBloom(Tonemap tonemap, float strength = 1.0f) {
            PostSettings settings = Settings(tonemap);
            settings.bloom.strength = strength;
            return settings;
        }

        PostSettings WithLdr(Tonemap tonemap, bool fxaa, float vignetteStrength = 0.0f) {
            PostSettings settings = Settings(tonemap);
            settings.ldr.fxaa = fxaa;
            settings.ldr.vignette.strength = vignetteStrength;
            return settings;
        }

        PostSettings WithDepthOfField(Tonemap tonemap, float aperture = 1.0f) {
            PostSettings settings = Settings(tonemap);
            settings.depthOfField.aperture = aperture;
            return settings;
        }

        PostSettings WithMotionBlur(Tonemap tonemap, float strength = 1.0f) {
            PostSettings settings = Settings(tonemap);
            settings.motionBlur.strength = strength;
            return settings;
        }

        /// A target of the picture's size that a pass wrote, as the MotionPass leaves its own
        IntrusivePtr<IRenderTarget> WrittenTarget(Fixture& fixture) {
            IntrusivePtr<IRenderTarget> target = fixture.renderer.CreateColorTarget(kWidth, kHeight, ColorFormat::Rgba16Float);
            PassDesc pass;
            pass.target = target.Get();
            fixture.device->BeginPass(pass);
            fixture.device->EndPass();
            return target;
        }

        /// What Renderer3D hands Resolve() of the depth its lit pass wrote
        struct DepthFixture {
            explicit DepthFixture(RecordingGpuDevice& device) : texture(device.CreateDepthTexture(kWidth, kHeight)) {
                PassDesc pass;
                pass.colorAttachment = false;
                pass.depth = PassDepth{texture.Get(), PassLoadOp::Clear, 1.0f};
                device.BeginPass(pass);
                device.EndPass();
            }

            [[nodiscard]] SceneDepth Depth() const {
                return SceneDepth{texture.Get(), 0.1f, 100.0f, 0.5f, static_cast<float>(kWidth) / static_cast<float>(kHeight)};
            }

            IntrusivePtr<IGpuDepthTexture> texture;
        };

        /// The shaders of the draws from @p first on, in order
        Vector<PoolString> ShadersFrom(const Vector<RecordedDraw>& draws, size_t first) {
            Vector<PoolString> shaders;
            for (size_t i = first; i < draws.size(); ++i) {
                shaders.push_back(draws[i].pipeline->GetDesc().shader);
            }
            return shaders;
        }

        constexpr uint8_t kOutputClearRed = 77;

        /// What Renderer3D passes to Resolve(): the output the last pass writes
        struct OutputFixture : Fixture {
            OutputFixture() {
                output = New<RecordedRenderTarget>(kWidth, kHeight, ColorFormat::Output);
                outputPass.target = output.Get();
                outputPass.clearColor = Color{kOutputClearRed, 2, 3, 255};
            }

            IntrusivePtr<RecordedRenderTarget> output;
            PassDesc outputPass;
        };

    }  // namespace

    TEST(PostChainTest, TheTargetIsAFloatTargetOfTheOutputsSizeKeptWhileTheSizeStays) {
        Fixture fixture;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Aces)));
        IRenderTarget* const first = &fixture.chain.ColorTarget();
        EXPECT_EQ(first->GetColorFormat(), ColorFormat::Rgba16Float);
        EXPECT_EQ(first->GetWidth(), kWidth);
        EXPECT_EQ(first->GetHeight(), kHeight);

        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Aces, 2.0f)));
        EXPECT_EQ(&fixture.chain.ColorTarget(), first);
    }

    TEST(PostChainTest, AResizeMakesTheTargetAgainAndKeepsThePipeline) {
        Fixture fixture;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Agx)));
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth * 2, kHeight, Settings(Tonemap::Agx)));

        EXPECT_EQ(fixture.chain.ColorTarget().GetWidth(), kWidth * 2);
        EXPECT_EQ(fixture.chain.ColorTarget().GetHeight(), kHeight);
        EXPECT_EQ(fixture.device->pipelinesCreated, 1u);
    }

    TEST(PostChainTest, ResolveIsOnePassWithOneDrawThatSamplesTheTargetOverTheWholeOutput) {
        Fixture fixture;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Aces, 0.5f)));
        fixture.DrawIntoTarget();
        const size_t before = fixture.device->commands.size();

        PassDesc output;
        output.colorLoadOp = PassLoadOp::Load;
        output.depth = PassDepth{};
        fixture.chain.Resolve(*fixture.device, output);

        EXPECT_TRUE(fixture.device->errors.empty()) << fixture.device->errors.front().c_str();
        ASSERT_EQ(fixture.device->commands.size() - before, 8u);
        const GpuCommand& begin = fixture.device->commands[before];
        ASSERT_EQ(begin.kind, GpuCommandKind::BeginPass);
        EXPECT_EQ(begin.pass.target, nullptr);
        EXPECT_EQ(begin.pass.colorLoadOp, PassLoadOp::Clear);
        EXPECT_FALSE(begin.pass.depth.has_value());
        EXPECT_EQ(fixture.device->CountCommands(GpuCommandKind::DrawIndexed), 1u);
        EXPECT_EQ(fixture.device->commands.back().kind, GpuCommandKind::EndPass);

        const Vector<RecordedDraw>& draws = fixture.device->draws;
        ASSERT_EQ(draws.size(), 1u);
        const RecordedDraw& draw = draws.back();
        ASSERT_NE(draw.pipeline, nullptr);
        EXPECT_EQ(draw.pipeline->GetDesc().shader, ShaderIds::tonemapAces);
        EXPECT_EQ(draw.pipeline->GetDesc().colorFormat, ColorFormat::Output);
        EXPECT_EQ(draw.targetTextures[0], &fixture.chain.ColorTarget());
        EXPECT_EQ(draw.indexCount, 3u);
        EXPECT_EQ(draw.frameVertices.size(), 3 * sizeof(Vec2));
        EXPECT_EQ(draw.ConstantsAs<TonemapConstants>(ConstantsSlot::Frame).exposure, 0.5f);
        EXPECT_EQ(draw.viewport.w, static_cast<float>(kWidth));
        EXPECT_EQ(draw.viewport.h, static_cast<float>(kHeight));
    }

    TEST(PostChainTest, EachOperatorHasItsOwnShaderAndSwitchingBackRemakesNothing) {
        Fixture fixture;
        const Tonemap order[] = {Tonemap::Aces, Tonemap::Agx, Tonemap::Aces};
        ShaderId seen[3];
        for (size_t i = 0; i < 3; ++i) {
            ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(order[i])));
            fixture.DrawIntoTarget();
            fixture.chain.Resolve(*fixture.device, PassDesc{});
            seen[i] = fixture.device->draws.back().pipeline->GetDesc().shader;
        }
        EXPECT_EQ(seen[0], ShaderIds::tonemapAces);
        EXPECT_EQ(seen[1], ShaderIds::tonemapAgx);
        EXPECT_EQ(seen[2], ShaderIds::tonemapAces);
        EXPECT_EQ(fixture.device->pipelinesCreated, 2u);
    }

    TEST(PostChainTest, ADeviceWithoutTheFloatFormatGivesAnErrorAndRecordsNothing) {
        Fixture fixture;
        fixture.device->supportsRgba16Float = false;

        const auto prepared = fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Aces));

        ASSERT_FALSE(prepared.has_value());
        EXPECT_NE(prepared.error().find("float"), String::npos);
        EXPECT_TRUE(fixture.device->commands.empty());
        EXPECT_EQ(fixture.device->pipelinesCreated, 0u);
    }

    TEST(PostChainTest, NoTonemapAnExposureThatIsNotPositiveAndNoSizeAreRefused) {
        Fixture fixture;
        EXPECT_FALSE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::None)));
        EXPECT_FALSE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Aces, 0.0f)));
        EXPECT_FALSE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Aces, std::numeric_limits<float>::quiet_NaN())));
        EXPECT_FALSE(fixture.chain.Prepare(fixture.renderer, *fixture.device, 0, kHeight, Settings(Tonemap::Aces)));
        EXPECT_EQ(fixture.device->pipelinesCreated, 0u);
    }

    TEST(PostChainTest, ADeviceThatRefusesThePipelineGivesAnErrorThatNamesTheShader) {
        Fixture fixture;
        fixture.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::tonemapAgx; };

        const auto prepared = fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Agx));

        ASSERT_FALSE(prepared.has_value());
        EXPECT_NE(prepared.error().find("TonemapAgx"), String::npos);
    }

    TEST(PostChainTest, ResetLetsGoOfTheTargetAndThePipelines) {
        Fixture fixture;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Aces)));
        fixture.chain.Reset();
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Aces)));

        EXPECT_EQ(fixture.device->pipelinesCreated, 2u);
    }

    TEST(PostChainTest, ABloomIsRecordedBeforeTheTonemapInOneResolveAndAddsIntoTheTarget) {
        Fixture fixture;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithBloom(Tonemap::Aces)));
        fixture.DrawIntoTarget();
        const size_t passesBefore = fixture.device->CountCommands(GpuCommandKind::BeginPass);

        fixture.chain.Resolve(*fixture.device, PassDesc{});

        EXPECT_TRUE(fixture.device->errors.empty()) << fixture.device->errors.front().c_str();
        const auto passes = fixture.device->CommandsOf(GpuCommandKind::BeginPass);
        const size_t levels = BloomChain::FitLevels(kWidth, kHeight, BloomSettings{}.levels);
        ASSERT_EQ(passes.size() - passesBefore, 2 * levels + 1);
        EXPECT_EQ(passes[passesBefore]->pass.target->GetWidth(), kWidth / 2);
        const GpuCommand& merge = *passes[passes.size() - 2];
        EXPECT_EQ(merge.pass.target, &fixture.chain.ColorTarget());
        EXPECT_EQ(merge.pass.colorLoadOp, PassLoadOp::Load);
        EXPECT_EQ(passes.back()->pass.target, nullptr);
        EXPECT_EQ(fixture.device->draws.back().pipeline->GetDesc().shader, ShaderIds::tonemapAces);
        EXPECT_EQ(fixture.device->draws.back().targetTextures[0], &fixture.chain.ColorTarget());
    }

    TEST(PostChainTest, WithoutABloomTheCommandsAreTheTonemapPassAlone) {
        Fixture fixture;
        PostSettings settings = Settings(Tonemap::Aces);
        settings.bloom.threshold = 3.0f;  // every other bloom value is set, only the strength is 0
        settings.bloom.levels = 2;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, settings));
        fixture.DrawIntoTarget();
        const size_t before = fixture.device->commands.size();

        fixture.chain.Resolve(*fixture.device, PassDesc{});

        EXPECT_EQ(fixture.device->commands.size() - before, 8u);
        EXPECT_EQ(fixture.device->pipelinesCreated, 1u);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 1u);
    }

    TEST(PostChainTest, ABloomWithNoTonemapIsTheNoTonemapErrorAndMakesNothing) {
        Fixture fixture;

        const auto prepared = fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithBloom(Tonemap::None));

        ASSERT_FALSE(prepared.has_value());
        EXPECT_NE(prepared.error().find("tonemap"), String::npos);
        EXPECT_EQ(fixture.device->pipelinesCreated, 0u);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 0u);
    }

    TEST(PostChainTest, ABloomThePipelineOfWhichIsRefusedIsOneWarningAndTheTonemapRunsAlone) {
        Fixture fixture;
        fixture.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::bloomUpsample; };
        LogRecorder log;

        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithBloom(Tonemap::Aces)));
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithBloom(Tonemap::Aces)));
        fixture.DrawIntoTarget();
        const size_t before = fixture.device->commands.size();
        fixture.chain.Resolve(*fixture.device, PassDesc{});

        EXPECT_EQ(fixture.device->commands.size() - before, 8u);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"PostChain", "bloom"}), 1u);
    }

    TEST(PostChainTest, BloomOffAfterBloomLetsGoOfTheLevelsAndTheNextBloomMakesThemAgainWithoutNewPipelines) {
        Fixture fixture;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithBloom(Tonemap::Aces)));
        const uint32_t madeWithBloom = fixture.renderer.colorTargetsMade;
        ASSERT_GT(madeWithBloom, 1u);

        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Aces)));
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithBloom(Tonemap::Aces)));

        EXPECT_EQ(fixture.renderer.colorTargetsMade, 2 * madeWithBloom - 1);  // the HDR target stays, the levels are made again
        EXPECT_EQ(fixture.device->pipelinesCreated, 4u);                      // the tonemap and the three of the bloom, once
    }

    TEST(PostChainTest, FxaaMakesTheTonemapWriteTheChainsFirstTargetAndFxaaWriteTheOutput) {
        OutputFixture fixture;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithLdr(Tonemap::Aces, true)));
        fixture.DrawIntoTarget();
        const size_t passesBefore = fixture.device->CountCommands(GpuCommandKind::BeginPass);

        fixture.chain.Resolve(*fixture.device, fixture.outputPass);

        EXPECT_TRUE(fixture.device->errors.empty()) << fixture.device->errors.front().c_str();
        const auto passes = fixture.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size() - passesBefore, 2u);
        const GpuCommand& tonemap = *passes[passesBefore];
        const GpuCommand& fxaa = *passes[passesBefore + 1];
        ASSERT_NE(tonemap.pass.target, nullptr);
        EXPECT_NE(tonemap.pass.target, fixture.output.Get());
        EXPECT_EQ(tonemap.pass.target->GetColorFormat(), ColorFormat::Output);
        EXPECT_EQ(tonemap.pass.colorLoadOp, PassLoadOp::Clear);
        EXPECT_EQ(tonemap.pass.clearColor.r, 0);
        EXPECT_EQ(fxaa.pass.target, fixture.output.Get());
        EXPECT_EQ(fxaa.pass.clearColor.r, kOutputClearRed);

        const Vector<RecordedDraw>& draws = fixture.device->draws;
        ASSERT_EQ(draws.size(), 2u);
        EXPECT_EQ(draws[0].pipeline->GetDesc().shader, ShaderIds::tonemapAces);
        EXPECT_EQ(draws[0].targetTextures[0], &fixture.chain.ColorTarget());
        EXPECT_EQ(draws[0].ConstantsAs<TonemapConstants>(ConstantsSlot::Frame).exposure, 1.0f);
        EXPECT_EQ(draws[1].pipeline->GetDesc().shader, ShaderIds::fxaa);
        EXPECT_EQ(draws[1].targetTextures[0], tonemap.pass.target);
    }

    TEST(PostChainTest, GradeAndFxaaAreThreePassesTheLastOfThemIntoTheOutput) {
        OutputFixture fixture;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithLdr(Tonemap::Agx, true, 0.5f)));
        fixture.DrawIntoTarget();
        const size_t passesBefore = fixture.device->CountCommands(GpuCommandKind::BeginPass);

        fixture.chain.Resolve(*fixture.device, fixture.outputPass);

        EXPECT_TRUE(fixture.device->errors.empty()) << fixture.device->errors.front().c_str();
        const auto passes = fixture.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size() - passesBefore, 3u);
        const Vector<RecordedDraw>& draws = fixture.device->draws;
        ASSERT_EQ(draws.size(), 3u);
        EXPECT_EQ(draws[0].pipeline->GetDesc().shader, ShaderIds::tonemapAgx);
        EXPECT_EQ(draws[1].pipeline->GetDesc().shader, ShaderIds::colorGradeVignette);
        EXPECT_EQ(draws[2].pipeline->GetDesc().shader, ShaderIds::fxaa);
        EXPECT_EQ(draws[1].targetTextures[0], passes[passesBefore]->pass.target);
        EXPECT_EQ(draws[2].targetTextures[0], passes[passesBefore + 1]->pass.target);
        EXPECT_NE(passes[passesBefore]->pass.target, passes[passesBefore + 1]->pass.target);
        EXPECT_EQ(passes[passesBefore + 2]->pass.target, fixture.output.Get());
    }

    TEST(PostChainTest, ABloomAndLdrStepsInOneResolveAreTheBloomPassesThenTheTonemapThenTheLdrPasses) {
        OutputFixture fixture;
        PostSettings settings = WithLdr(Tonemap::Aces, true);
        settings.bloom.strength = 1.0f;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, settings));
        fixture.DrawIntoTarget();
        const size_t passesBefore = fixture.device->CountCommands(GpuCommandKind::BeginPass);

        fixture.chain.Resolve(*fixture.device, fixture.outputPass);

        EXPECT_TRUE(fixture.device->errors.empty()) << fixture.device->errors.front().c_str();
        const auto passes = fixture.device->CommandsOf(GpuCommandKind::BeginPass);
        const size_t levels = BloomChain::FitLevels(kWidth, kHeight, BloomSettings{}.levels);
        ASSERT_EQ(passes.size() - passesBefore, 2 * levels + 2);
        const Vector<RecordedDraw>& draws = fixture.device->draws;
        ASSERT_EQ(draws.size(), 2 * levels + 2);
        EXPECT_EQ(draws[2 * levels - 1].pipeline->GetDesc().shader, ShaderIds::bloomUpsample);
        EXPECT_EQ(draws[2 * levels].pipeline->GetDesc().shader, ShaderIds::tonemapAces);
        EXPECT_EQ(draws[2 * levels + 1].pipeline->GetDesc().shader, ShaderIds::fxaa);
        EXPECT_EQ(passes.back()->pass.target, fixture.output.Get());
    }

    TEST(PostChainTest, LdrStepsWithNoTonemapAreTheNoTonemapErrorAndMakeNothing) {
        Fixture fixture;

        const auto prepared = fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithLdr(Tonemap::None, true, 0.5f));

        ASSERT_FALSE(prepared.has_value());
        EXPECT_NE(prepared.error().find("tonemap"), String::npos);
        EXPECT_EQ(fixture.device->pipelinesCreated, 0u);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 0u);
    }

    TEST(PostChainTest, LdrStepsOnADeviceWithoutTheFloatFormatAreTheErrorAndMakeNothing) {
        Fixture fixture;
        fixture.device->supportsRgba16Float = false;

        EXPECT_FALSE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithLdr(Tonemap::Aces, true)));

        EXPECT_EQ(fixture.device->pipelinesCreated, 0u);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 0u);
    }

    TEST(PostChainTest, TurningTheStepsOffLetsGoOfTheirTargetsAndTheTonemapWritesTheOutputAgain) {
        OutputFixture fixture;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithLdr(Tonemap::Aces, true, 0.5f)));
        const uint32_t madeWithLdr = fixture.renderer.colorTargetsMade;
        ASSERT_EQ(madeWithLdr, 3u);  // the HDR target and the two of the LDR path

        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, Settings(Tonemap::Aces)));
        fixture.DrawIntoTarget();
        const size_t before = fixture.device->commands.size();
        fixture.chain.Resolve(*fixture.device, fixture.outputPass);

        EXPECT_EQ(fixture.device->commands.size() - before, 8u);
        EXPECT_EQ(fixture.device->CommandsOf(GpuCommandKind::BeginPass).back()->pass.target, fixture.output.Get());
        EXPECT_EQ(fixture.device->CommandsOf(GpuCommandKind::BeginPass).back()->pass.clearColor.r, kOutputClearRed);

        const uint32_t pipelines = fixture.device->pipelinesCreated;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithLdr(Tonemap::Aces, true, 0.5f)));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, madeWithLdr + 2);  // the two LDR targets are made again, the HDR one is kept
        EXPECT_EQ(fixture.device->pipelinesCreated, pipelines);
    }

    TEST(PostChainTest, AnLdrTargetTheRendererRefusesIsOneWarningAndTheTonemapWritesTheOutputAlone) {
        OutputFixture fixture;
        fixture.renderer.colorTargetLimit = 1;  // the HDR target only
        LogRecorder log;

        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithLdr(Tonemap::Aces, true)));
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithLdr(Tonemap::Aces, true)));
        fixture.DrawIntoTarget();
        const size_t before = fixture.device->commands.size();
        fixture.chain.Resolve(*fixture.device, fixture.outputPass);

        EXPECT_EQ(fixture.device->commands.size() - before, 8u);
        EXPECT_EQ(fixture.device->CommandsOf(GpuCommandKind::BeginPass).back()->pass.target, fixture.output.Get());
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"PostChain", "LDR"}), 1u);
    }

    TEST(PostChainTest, AnLdrPipelineTheDeviceRefusesIsOneWarningAndTheTonemapWritesTheOutputAlone) {
        OutputFixture fixture;
        fixture.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::fxaa; };
        LogRecorder log;

        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithLdr(Tonemap::Aces, true)));
        fixture.DrawIntoTarget();
        const size_t before = fixture.device->commands.size();
        fixture.chain.Resolve(*fixture.device, fixture.outputPass);

        EXPECT_EQ(fixture.device->commands.size() - before, 8u);
        EXPECT_EQ(fixture.device->CommandsOf(GpuCommandKind::BeginPass).back()->pass.target, fixture.output.Get());
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"PostChain", "LDR"}), 1u);
    }

    TEST(PostChainTest, ADepthOfFieldThatIsOffRecordsTheCommandsOfTheTonemapAloneAndKeepsNothing) {
        Fixture fixture;
        const DepthFixture depth(*fixture.device);
        const SceneDepth scene = depth.Depth();
        PostSettings settings = WithDepthOfField(Tonemap::Aces, 0.0f);
        settings.depthOfField.focusDistance = 3.0f;  // every other value is set, only the aperture is 0
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, settings));
        fixture.DrawIntoTarget();
        const size_t before = fixture.device->commands.size();

        fixture.chain.Resolve(*fixture.device, PassDesc{}, &scene);

        EXPECT_EQ(fixture.device->commands.size() - before, 8u);
        EXPECT_EQ(fixture.device->pipelinesCreated, 1u);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 1u);
    }

    TEST(PostChainTest, TheDepthOfFieldIsRecordedBeforeTheBloomAndTheBloomBeforeTheTonemap) {
        Fixture fixture;
        const DepthFixture depth(*fixture.device);
        const SceneDepth scene = depth.Depth();
        PostSettings settings = WithDepthOfField(Tonemap::Aces);
        settings.bloom.strength = 1.0f;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, settings));
        fixture.DrawIntoTarget();
        const size_t first = fixture.device->draws.size();

        fixture.chain.Resolve(*fixture.device, PassDesc{}, &scene);

        EXPECT_TRUE(fixture.device->errors.empty()) << fixture.device->errors.front().c_str();
        const Vector<PoolString> shaders = ShadersFrom(fixture.device->draws, first);
        ASSERT_GT(shaders.size(), 5u);
        EXPECT_EQ(shaders[0], ShaderIds::depthOfFieldPrefilter);
        EXPECT_EQ(shaders[3], ShaderIds::depthOfFieldComposite);
        EXPECT_EQ(shaders[4], ShaderIds::bloomThreshold);
        EXPECT_EQ(shaders.back(), ShaderIds::tonemapAces);
    }

    TEST(PostChainTest, WithoutADepthOrUnderAViewNoDepthOfFieldIsRecorded) {
        Fixture fixture;
        const DepthFixture depth(*fixture.device);
        const SceneDepth scene = depth.Depth();
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithDepthOfField(Tonemap::Aces)));
        fixture.DrawIntoTarget();
        size_t first = fixture.device->draws.size();
        fixture.chain.Resolve(*fixture.device, PassDesc{});
        EXPECT_EQ(ShadersFrom(fixture.device->draws, first), (Vector<PoolString>{ShaderIds::tonemapAces}));

        PostSettings viewed = WithDepthOfField(Tonemap::Aces);
        viewed.view = PostView::Depth;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, viewed));
        fixture.DrawIntoTarget();
        first = fixture.device->draws.size();
        fixture.chain.Resolve(*fixture.device, PassDesc{}, &scene);
        EXPECT_EQ(ShadersFrom(fixture.device->draws, first), (Vector<PoolString>{ShaderIds::sceneDepthView}));
    }

    TEST(PostChainTest, TheMotionBlurFollowsTheAntiAliasingAndTheDepthOfFieldAndTheBloomAndTheTonemapReadWhatItWrote) {
        Fixture fixture;
        const DepthFixture depth(*fixture.device);
        const DepthFixture previousDepth(*fixture.device);
        const SceneDepth scene = depth.Depth();
        const IntrusivePtr<IRenderTarget> motion = WrittenTarget(fixture);
        PostSettings settings = WithMotionBlur(Tonemap::Aces);
        settings.depthOfField.aperture = 1.0f;
        settings.bloom.strength = 1.0f;
        settings.taa.enabled = true;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, settings));
        EXPECT_TRUE(fixture.chain.MotionBlurActive());
        fixture.DrawIntoTarget();
        fixture.chain.AdvanceTemporal(TemporalStep::Drop, Vec2{}, false);
        const TemporalInput history{previousDepth.texture.Get(), Mat4::Identity(), 0.1f, 100.0f};
        const size_t first = fixture.device->draws.size();

        fixture.chain.Resolve(*fixture.device, PassDesc{}, &scene, motion.Get(), &history);

        EXPECT_TRUE(fixture.device->errors.empty()) << fixture.device->errors.front().c_str();
        const Vector<PoolString> shaders = ShadersFrom(fixture.device->draws, first);
        ASSERT_GT(shaders.size(), 11u);
        EXPECT_EQ(shaders[0], ShaderIds::temporalResolve);
        EXPECT_EQ(shaders[2], ShaderIds::depthOfFieldPrefilter);
        EXPECT_EQ(shaders[5], ShaderIds::depthOfFieldComposite);
        EXPECT_EQ(shaders[6], ShaderIds::motionBlurTileX);
        EXPECT_EQ(shaders[9], ShaderIds::motionBlurGather);
        EXPECT_EQ(shaders[10], ShaderIds::bloomThreshold);
        const Vector<RecordedDraw>& draws = fixture.device->draws;
        EXPECT_EQ(draws[first + 9].targetTextures[0], &fixture.chain.ColorTarget());
        const IRenderTarget* const blurred = draws[first + 10].targetTextures[0];
        EXPECT_NE(blurred, &fixture.chain.ColorTarget());
        EXPECT_EQ(draws.back().targetTextures[0], blurred);
    }

    TEST(PostChainTest, AMotionBlurThatIsOffOrUnderAViewKeepsNothingAndRecordsTheCommandsWithoutIt) {
        Fixture fixture;
        const DepthFixture depth(*fixture.device);
        const SceneDepth scene = depth.Depth();
        const IntrusivePtr<IRenderTarget> motion = WrittenTarget(fixture);
        const uint32_t targets = fixture.renderer.colorTargetsMade;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithMotionBlur(Tonemap::Aces, 0.0f)));
        EXPECT_FALSE(fixture.chain.MotionBlurActive());
        fixture.DrawIntoTarget();
        const size_t before = fixture.device->commands.size();

        fixture.chain.Resolve(*fixture.device, PassDesc{}, &scene, motion.Get());

        EXPECT_EQ(fixture.device->commands.size() - before, 8u);
        EXPECT_EQ(fixture.device->pipelinesCreated, 1u);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, targets + 1);

        PostSettings viewed = WithMotionBlur(Tonemap::Aces);
        viewed.view = PostView::Depth;
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, viewed));
        EXPECT_FALSE(fixture.chain.MotionBlurActive());
        EXPECT_EQ(fixture.renderer.colorTargetsMade, targets + 1);
    }

    TEST(PostChainTest, WithoutMotionVectorsOrWithARefusedPipelineThePictureIsSharpAndTheRefusalWarnsOnce) {
        Fixture fixture;
        const DepthFixture depth(*fixture.device);
        const SceneDepth scene = depth.Depth();
        ASSERT_TRUE(fixture.chain.Prepare(fixture.renderer, *fixture.device, kWidth, kHeight, WithMotionBlur(Tonemap::Aces)));
        fixture.DrawIntoTarget();
        size_t first = fixture.device->draws.size();
        fixture.chain.Resolve(*fixture.device, PassDesc{}, &scene);
        EXPECT_EQ(ShadersFrom(fixture.device->draws, first), (Vector<PoolString>{ShaderIds::tonemapAces}));

        Fixture refused;
        refused.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::motionBlurGather; };
        const DepthFixture refusedDepth(*refused.device);
        const SceneDepth refusedScene = refusedDepth.Depth();
        const IntrusivePtr<IRenderTarget> motion = WrittenTarget(refused);
        LogRecorder log;
        for (int frame = 0; frame < 2; ++frame) {
            ASSERT_TRUE(refused.chain.Prepare(refused.renderer, *refused.device, kWidth, kHeight, WithMotionBlur(Tonemap::Aces)));
            EXPECT_FALSE(refused.chain.MotionBlurActive());
            refused.DrawIntoTarget();
            first = refused.device->draws.size();
            refused.chain.Resolve(*refused.device, PassDesc{}, &refusedScene, motion.Get());
            EXPECT_EQ(ShadersFrom(refused.device->draws, first), (Vector<PoolString>{ShaderIds::tonemapAces}));
            EXPECT_EQ(refused.device->draws.back().targetTextures[0], &refused.chain.ColorTarget());
        }
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"PostChain", "motion blur"}), 1u);
    }

}  // namespace BECore::Tests
