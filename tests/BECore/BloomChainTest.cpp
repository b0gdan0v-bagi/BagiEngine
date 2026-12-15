#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/BloomChain.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kWidth = 320;
        constexpr uint32_t kHeight = 200;

        struct Fixture {
            Fixture() {
                device = New<RecordingGpuDevice>();
                renderer.SetGpuDevice(device);
            }

            /// What Renderer3D does before the chain: the lit pass writes the HDR target
            void MakeHdr(uint32_t width = kWidth, uint32_t height = kHeight) {
                hdr = renderer.CreateColorTarget(width, height, ColorFormat::Rgba16Float);
                PassDesc pass;
                pass.target = hdr.Get();
                device->BeginPass(pass);
                device->EndPass();
            }

            [[nodiscard]] std::expected<void, String> Prepare(const BloomSettings& settings, uint32_t width = kWidth, uint32_t height = kHeight) {
                return chain.Prepare(renderer, *device, width, height, settings);
            }

            /// The passes of the chain: every BeginPass but the first, which is the lit pass of MakeHdr()
            [[nodiscard]] Vector<const GpuCommand*> ChainPasses() const {
                Vector<const GpuCommand*> all = device->CommandsOf(GpuCommandKind::BeginPass);
                all.erase(all.begin());
                return all;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            BloomChain chain;
            IntrusivePtr<IRenderTarget> hdr;
        };

        BloomSettings Bloom(float strength = 1.0f, uint32_t levels = 5) {
            BloomSettings settings;
            settings.strength = strength;
            settings.levels = levels;
            return settings;
        }

    }  // namespace

    TEST(BloomChainTest, FiveLevelsAreTenPassesInTheOrderOfTheDualFilterAndEachReadsWhatAnEarlierOneWrote) {
        Fixture fixture;
        fixture.MakeHdr();
        ASSERT_TRUE(fixture.Prepare(Bloom()));
        fixture.chain.Record(*fixture.device, *fixture.hdr);

        EXPECT_TRUE(fixture.device->errors.empty()) << fixture.device->errors.front().c_str();
        const Vector<const GpuCommand*> passes = fixture.ChainPasses();
        const Vector<RecordedDraw>& draws = fixture.device->draws;
        ASSERT_EQ(passes.size(), 10u);
        ASSERT_EQ(draws.size(), 10u);

        // The threshold, four downsamples, four upsamples and the merge into the HDR target; -1 is the HDR target
        const Array<BloomStep, 10> steps{BloomStep::Threshold, BloomStep::Downsample, BloomStep::Downsample, BloomStep::Downsample, BloomStep::Downsample,
                                         BloomStep::Upsample,  BloomStep::Upsample,   BloomStep::Upsample,   BloomStep::Upsample,   BloomStep::Upsample};
        const Array<int, 10> targetLevel{0, 1, 2, 3, 4, 3, 2, 1, 0, -1};
        const Array<int, 10> sourceLevel{-1, 0, 1, 2, 3, 4, 3, 2, 1, 0};
        const Array<uint32_t, 5> widths{160, 80, 40, 20, 10};
        const Array<uint32_t, 5> heights{100, 50, 25, 12, 6};
        for (size_t i = 0; i < 10; ++i) {
            // The first five passes each write a new level, in the order of the levels
            const IRenderTarget* const target = passes[i]->pass.target;
            const IRenderTarget* const expectedSource = sourceLevel[i] < 0 ? fixture.hdr.Get() : passes[sourceLevel[i]]->pass.target;
            EXPECT_EQ(draws[i].pipeline->GetDesc().shader, BloomChain::MakePipelineDesc(steps[i]).shader) << i;
            EXPECT_EQ(passes[i]->pass.colorLoadOp, steps[i] == BloomStep::Upsample ? PassLoadOp::Load : PassLoadOp::Clear) << i;
            EXPECT_EQ(passes[i]->pass.clearColor.a, 0) << i;
            EXPECT_FALSE(passes[i]->pass.depth.has_value()) << i;
            EXPECT_EQ(draws[i].targetTextures[0], expectedSource) << i;
            ASSERT_NE(target, nullptr) << i;
            if (targetLevel[i] < 0) {
                EXPECT_EQ(target, fixture.hdr.Get());
            } else {
                EXPECT_EQ(target, passes[targetLevel[i]]->pass.target) << i;
                EXPECT_EQ(target->GetColorFormat(), ColorFormat::Rgba16Float) << i;
                EXPECT_EQ(target->GetWidth(), widths[targetLevel[i]]) << i;
                EXPECT_EQ(target->GetHeight(), heights[targetLevel[i]]) << i;
            }
            EXPECT_EQ(draws[i].viewport.w, static_cast<float>(target->GetWidth())) << i;
            EXPECT_EQ(draws[i].viewport.h, static_cast<float>(target->GetHeight())) << i;
            EXPECT_EQ(draws[i].indexCount, 3u) << i;
        }
    }

    TEST(BloomChainTest, ThePipelinesAreTheThreeOfMakePipelineDescAndTheUpsampleAddsIntoItsTarget) {
        Fixture fixture;
        fixture.MakeHdr();
        ASSERT_TRUE(fixture.Prepare(Bloom()));
        fixture.chain.Record(*fixture.device, *fixture.hdr);

        const Vector<RecordedDraw>& draws = fixture.device->draws;
        ASSERT_EQ(draws.size(), 10u);
        EXPECT_EQ(fixture.device->pipelinesCreated, 3u);
        EXPECT_EQ(draws[5].pipeline, draws[9].pipeline);
        EXPECT_NE(draws[0].pipeline, draws[1].pipeline);
        EXPECT_EQ(draws[1].pipeline, draws[2].pipeline);
        for (const BloomStep step : {BloomStep::Threshold, BloomStep::Downsample, BloomStep::Upsample}) {
            const PipelineDesc desc = BloomChain::MakePipelineDesc(step);
            EXPECT_EQ(desc.colorFormat, ColorFormat::Rgba16Float);
            EXPECT_EQ(desc.blend, step == BloomStep::Upsample ? BlendMode::Add : BlendMode::Alpha);
            EXPECT_FALSE(desc.depthTest);
            EXPECT_EQ(desc.depthFormat, DepthFormat::None);
        }
    }

    TEST(BloomChainTest, ThePipelinesAreMadeOnceAcrossFramesAndASecondPrepareOfTheSameSizeMakesNoTarget) {
        Fixture fixture;
        fixture.MakeHdr();
        ASSERT_TRUE(fixture.Prepare(Bloom()));
        const uint32_t targets = fixture.renderer.colorTargetsMade;

        ASSERT_TRUE(fixture.Prepare(Bloom(2.0f)));
        fixture.chain.Record(*fixture.device, *fixture.hdr);
        ASSERT_TRUE(fixture.Prepare(Bloom(3.0f)));
        fixture.chain.Record(*fixture.device, *fixture.hdr);

        EXPECT_EQ(fixture.renderer.colorTargetsMade, targets);
        EXPECT_EQ(fixture.device->pipelinesCreated, 3u);
    }

    TEST(BloomChainTest, ANewSizeOrANewLevelCountMakesTheTargetsAgain) {
        Fixture fixture;
        ASSERT_TRUE(fixture.Prepare(Bloom()));
        const uint32_t first = fixture.renderer.colorTargetsMade;
        EXPECT_EQ(first, 5u);

        ASSERT_TRUE(fixture.Prepare(Bloom(), kWidth * 2, kHeight));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, first + 5);
        ASSERT_TRUE(fixture.Prepare(Bloom(1.0f, 3), kWidth * 2, kHeight));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, first + 5 + 3);
        EXPECT_EQ(fixture.device->pipelinesCreated, 3u);
    }

    TEST(BloomChainTest, StrengthGoesIntoTheScaleOfTheMergeAndTheOtherPassesTakeOne) {
        Fixture fixture;
        fixture.MakeHdr();
        BloomSettings settings = Bloom(1.5f);
        settings.threshold = 2.0f;
        settings.knee = 0.25f;
        ASSERT_TRUE(fixture.Prepare(settings));
        fixture.chain.Record(*fixture.device, *fixture.hdr);

        const Vector<RecordedDraw>& draws = fixture.device->draws;
        ASSERT_EQ(draws.size(), 10u);
        const BloomThresholdConstants threshold = draws[0].ConstantsAs<BloomThresholdConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(threshold.texelSize.x, 1.0f / static_cast<float>(kWidth));
        EXPECT_EQ(threshold.texelSize.y, 1.0f / static_cast<float>(kHeight));
        EXPECT_EQ(threshold.threshold, 2.0f);
        EXPECT_EQ(threshold.knee, 0.5f);  // a share of the threshold
        for (size_t i = 1; i < 9; ++i) {
            EXPECT_EQ(draws[i].ConstantsAs<BloomSampleConstants>(ConstantsSlot::Frame).scale, 1.0f) << i;
        }
        const BloomSampleConstants merge = draws[9].ConstantsAs<BloomSampleConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(merge.scale, 1.5f);
        EXPECT_EQ(merge.texelSize.x, 1.0f / 160.0f);
        // An upsample reads the smaller level, so its texel is that level's
        EXPECT_EQ(draws[5].ConstantsAs<BloomSampleConstants>(ConstantsSlot::Frame).texelSize.x, 1.0f / 10.0f);
    }

    TEST(BloomChainTest, ValuesOutOfRangeAreClamped) {
        Fixture fixture;
        fixture.MakeHdr();
        BloomSettings settings = Bloom(1.0f);
        settings.threshold = -3.0f;
        settings.knee = 7.0f;
        ASSERT_TRUE(fixture.Prepare(settings));
        fixture.chain.Record(*fixture.device, *fixture.hdr);
        const BloomThresholdConstants constants = fixture.device->draws[0].ConstantsAs<BloomThresholdConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(constants.threshold, 0.0f);
        EXPECT_EQ(constants.knee, 0.0f);

        settings.threshold = std::numeric_limits<float>::quiet_NaN();
        settings.knee = std::numeric_limits<float>::infinity();
        settings.strength = std::numeric_limits<float>::infinity();
        ASSERT_TRUE(fixture.Prepare(settings));
        fixture.chain.Record(*fixture.device, *fixture.hdr);
        const BloomThresholdConstants nan = fixture.device->draws[10].ConstantsAs<BloomThresholdConstants>(ConstantsSlot::Frame);
        EXPECT_FALSE(std::isnan(nan.threshold) || std::isnan(nan.knee));
        EXPECT_TRUE(std::isfinite(fixture.device->draws[19].ConstantsAs<BloomSampleConstants>(ConstantsSlot::Frame).scale));
    }

    TEST(BloomChainTest, AKneeAboveOneIsCutToOneAsAShareOfTheThreshold) {
        Fixture fixture;
        fixture.MakeHdr();
        BloomSettings settings = Bloom();
        settings.threshold = 2.0f;
        settings.knee = 7.0f;
        ASSERT_TRUE(fixture.Prepare(settings));
        fixture.chain.Record(*fixture.device, *fixture.hdr);

        const BloomThresholdConstants constants = fixture.device->draws[0].ConstantsAs<BloomThresholdConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(constants.threshold, 2.0f);
        EXPECT_EQ(constants.knee, 2.0f);
    }

    TEST(BloomChainTest, LevelsAreCutToWhatTheOutputHoldsAndNoLevelIsSmallerThanTwoTexels) {
        EXPECT_EQ(BloomChain::FitLevels(320, 200, 5), 5u);
        EXPECT_EQ(BloomChain::FitLevels(320, 200, 8), 6u);  // the short side: 200 >> 6 = 3 texels, 200 >> 7 = 1
        EXPECT_EQ(BloomChain::FitLevels(320, 200, 0), 1u);
        EXPECT_EQ(BloomChain::FitLevels(4096, 4096, 100), kMaxBloomLevels);
        EXPECT_EQ(BloomChain::FitLevels(4, 4, 5), 1u);
        EXPECT_EQ(BloomChain::FitLevels(3, 100, 5), 0u);
        EXPECT_EQ(BloomChain::FitLevels(100, 0, 5), 0u);

        for (const uint32_t side : {4u, 5u, 7u, 8u, 15u, 16u, 17u, 33u, 100u}) {
            Fixture fixture;
            fixture.MakeHdr(side, side * 3);
            ASSERT_TRUE(fixture.Prepare(Bloom(1.0f, kMaxBloomLevels), side, side * 3)) << side;
            fixture.chain.Record(*fixture.device, *fixture.hdr);
            EXPECT_TRUE(fixture.device->errors.empty()) << side;
            for (const GpuCommand* pass : fixture.ChainPasses()) {
                if (pass->pass.target != fixture.hdr.Get()) {
                    EXPECT_GE(std::min(pass->pass.target->GetWidth(), pass->pass.target->GetHeight()), 2u) << side;
                }
            }
        }
    }

    TEST(BloomChainTest, ReleaseLetsGoOfTheTargetsAndTheNextPrepareMakesThemAgainWithoutNewPipelines) {
        Fixture fixture;
        ASSERT_TRUE(fixture.Prepare(Bloom()));
        const uint32_t first = fixture.renderer.colorTargetsMade;

        fixture.chain.Release();
        ASSERT_TRUE(fixture.Prepare(Bloom()));

        EXPECT_EQ(fixture.renderer.colorTargetsMade, first + 5);
        EXPECT_EQ(fixture.device->pipelinesCreated, 3u);
    }

    TEST(BloomChainTest, ResetLetsGoOfThePipelinesToo) {
        Fixture fixture;
        ASSERT_TRUE(fixture.Prepare(Bloom()));
        fixture.chain.Reset();
        ASSERT_TRUE(fixture.Prepare(Bloom()));

        EXPECT_EQ(fixture.device->pipelinesCreated, 6u);
    }

    TEST(BloomChainTest, AStrengthNotAboveZeroADeviceWithoutTheFloatFormatAndATinyOutputAreErrorsThatRecordNothing) {
        Fixture fixture;
        EXPECT_FALSE(fixture.Prepare(Bloom(0.0f)));
        EXPECT_FALSE(fixture.Prepare(Bloom(-1.0f)));
        EXPECT_FALSE(fixture.Prepare(Bloom(std::numeric_limits<float>::quiet_NaN())));
        const auto tiny = fixture.Prepare(Bloom(), 3, 3);
        ASSERT_FALSE(tiny.has_value());
        EXPECT_NE(tiny.error().find("small"), String::npos);
        EXPECT_EQ(fixture.device->pipelinesCreated, 0u);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 0u);

        fixture.device->supportsRgba16Float = false;
        const auto prepared = fixture.Prepare(Bloom());
        ASSERT_FALSE(prepared.has_value());
        EXPECT_NE(prepared.error().find("float"), String::npos);
        EXPECT_TRUE(fixture.device->commands.empty());
        EXPECT_EQ(fixture.device->pipelinesCreated, 0u);
    }

    TEST(BloomChainTest, ADeviceThatRefusesAPipelineGivesAnErrorThatNamesTheShader) {
        Fixture fixture;
        fixture.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::bloomUpsample; };

        const auto prepared = fixture.Prepare(Bloom());

        ASSERT_FALSE(prepared.has_value());
        EXPECT_NE(prepared.error().find("BloomUpsample"), String::npos);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 0u);
    }

}  // namespace BECore::Tests
