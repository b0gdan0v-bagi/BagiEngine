#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/LdrChain.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <Common/RecordedRenderTarget.h>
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
        constexpr uint32_t kLutSize = 16;
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        constexpr uint8_t kClearRed = 10;

        struct Fixture {
            Fixture() {
                device = New<RecordingGpuDevice>();
                renderer.SetGpuDevice(device);
                output = New<RecordedRenderTarget>(kWidth, kHeight, ColorFormat::Output);
                outputPass.target = output.Get();
                outputPass.clearColor = Color{kClearRed, 20, 30, 255};
            }

            [[nodiscard]] IntrusivePtr<ITexture> MakeTable(uint32_t width, uint32_t height) {
                const Vector<uint8_t> pixels(size_t{width} * height * 4, 128);
                return renderer.CreateDataTexture(pixels.data(), width, height);
            }

            [[nodiscard]] IntrusivePtr<ITexture> MakeStrip() {
                return MakeTable(kLutSize * kLutSize, kLutSize);
            }

            [[nodiscard]] std::expected<void, String> Prepare(const LdrSettings& settings, uint32_t width = kWidth, uint32_t height = kHeight) {
                return chain.Prepare(renderer, *device, width, height, settings);
            }

            /// What PostChain does: the tonemap pass writes the first target, then the chain records its passes
            void Record() {
                PassDesc tonemap;
                tonemap.target = &chain.FirstTarget();
                device->BeginPass(tonemap);
                device->EndPass();
                chain.Record(*device, outputPass);
            }

            /// The passes of the chain: every BeginPass of one Record(), the tonemap pass of it left out
            [[nodiscard]] Vector<const GpuCommand*> Passes() const {
                Vector<const GpuCommand*> all = device->CommandsOf(GpuCommandKind::BeginPass);
                all.erase(all.begin());
                return all;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            LdrChain chain;
            IntrusivePtr<RecordedRenderTarget> output;
            PassDesc outputPass;
        };

        LdrSettings Fxaa() {
            LdrSettings settings;
            settings.fxaa = true;
            return settings;
        }

        LdrSettings Vignette(float strength = 0.5f, float radius = 0.25f) {
            LdrSettings settings;
            settings.vignette.strength = strength;
            settings.vignette.radius = radius;
            return settings;
        }

        void ExpectFullScreenPass(const GpuCommand& pass, const RecordedDraw& draw, const IRenderTarget* target, const IRenderTarget* source, LdrPass shader) {
            EXPECT_EQ(pass.pass.target, target);
            EXPECT_EQ(pass.pass.colorLoadOp, PassLoadOp::Clear);
            EXPECT_FALSE(pass.pass.depth.has_value());
            EXPECT_EQ(draw.targetTextures[0], source);
            EXPECT_EQ(draw.pipeline->GetDesc().shader, LdrChain::MakePipelineDesc(shader).shader);
            EXPECT_EQ(draw.indexCount, 3u);
            EXPECT_EQ(draw.viewport.w, static_cast<float>(kWidth));
            EXPECT_EQ(draw.viewport.h, static_cast<float>(kHeight));
        }

    }  // namespace

    TEST(LdrChainTest, FxaaAloneIsOnePassFromTheFirstTargetIntoTheOutput) {
        Fixture fixture;
        ASSERT_TRUE(LdrChain::AnyStepOn(Fxaa()));
        ASSERT_TRUE(fixture.Prepare(Fxaa()));
        fixture.Record();

        EXPECT_TRUE(fixture.device->errors.empty());
        const Vector<const GpuCommand*> passes = fixture.Passes();
        ASSERT_EQ(passes.size(), 1u);
        ASSERT_EQ(fixture.device->draws.size(), 1u);
        const RecordedDraw& draw = fixture.device->draws[0];
        ExpectFullScreenPass(*passes[0], draw, fixture.output.Get(), &fixture.chain.FirstTarget(), LdrPass::Fxaa);
        EXPECT_EQ(passes[0]->pass.clearColor.r, kClearRed);
        EXPECT_EQ(fixture.chain.FirstTarget().GetColorFormat(), ColorFormat::Output);
        EXPECT_EQ(fixture.chain.FirstTarget().GetWidth(), kWidth);
        EXPECT_EQ(fixture.chain.FirstTarget().GetHeight(), kHeight);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 1u);
        EXPECT_EQ(fixture.device->pipelinesCreated, 1u);
        EXPECT_EQ(draw.textures[1], nullptr);

        const FxaaConstants constants = draw.ConstantsAs<FxaaConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(constants.texelSize.x, 1.0f / static_cast<float>(kWidth));
        EXPECT_EQ(constants.texelSize.y, 1.0f / static_cast<float>(kHeight));
    }

    TEST(LdrChainTest, EachKindOfGradeIsOnePassOfItsPipelineAndTheTableIsAtSlotOneForTheTableVariantsOnly) {
        struct Case {
            bool lut;
            bool vignette;
            LdrPass pass;
        };
        for (const Case& test : {Case{true, false, LdrPass::GradeLut}, Case{false, true, LdrPass::GradeVignette}, Case{true, true, LdrPass::GradeLutVignette}}) {
            Fixture fixture;
            const IntrusivePtr<ITexture> strip = fixture.MakeStrip();
            LdrSettings settings;
            settings.grade.lut = test.lut ? strip : IntrusivePtr<ITexture>();
            settings.grade.strength = 0.5f;
            settings.vignette.strength = test.vignette ? 0.75f : 0.0f;
            settings.vignette.radius = 0.25f;
            ASSERT_TRUE(LdrChain::AnyStepOn(settings));
            ASSERT_TRUE(fixture.Prepare(settings));
            fixture.Record();

            EXPECT_TRUE(fixture.device->errors.empty());
            const Vector<const GpuCommand*> passes = fixture.Passes();
            ASSERT_EQ(passes.size(), 1u);
            ASSERT_EQ(fixture.device->draws.size(), 1u);
            const RecordedDraw& draw = fixture.device->draws[0];
            ExpectFullScreenPass(*passes[0], draw, fixture.output.Get(), &fixture.chain.FirstTarget(), test.pass);
            EXPECT_EQ(draw.textures[1], test.lut ? strip.Get() : nullptr);
            EXPECT_EQ(fixture.renderer.colorTargetsMade, 1u);
            EXPECT_EQ(fixture.device->pipelinesCreated, 1u);

            const GradeConstants constants = draw.ConstantsAs<GradeConstants>(ConstantsSlot::Frame);
            EXPECT_EQ(constants.lutSize, test.lut ? static_cast<float>(kLutSize) : 0.0f);
            EXPECT_EQ(constants.lutStrength, test.lut ? 0.5f : 0.0f);
            EXPECT_EQ(constants.vignetteStrength, test.vignette ? 0.75f : 0.0f);
            EXPECT_EQ(constants.vignetteRadius, 0.25f);
            EXPECT_EQ(constants.aspectRatio, static_cast<float>(kWidth) / static_cast<float>(kHeight));
        }
    }

    TEST(LdrChainTest, GradeAndFxaaAreTwoPassesThroughASecondTargetAndTheLastWritesTheOutput) {
        Fixture fixture;
        LdrSettings settings = Vignette();
        settings.grade.lut = fixture.MakeStrip();
        settings.fxaa = true;
        ASSERT_TRUE(fixture.Prepare(settings));
        fixture.Record();

        EXPECT_TRUE(fixture.device->errors.empty());
        const Vector<const GpuCommand*> passes = fixture.Passes();
        ASSERT_EQ(passes.size(), 2u);
        ASSERT_EQ(fixture.device->draws.size(), 2u);
        const IRenderTarget* const second = passes[0]->pass.target;
        ASSERT_NE(second, nullptr);
        EXPECT_NE(second, fixture.output.Get());
        EXPECT_NE(second, &fixture.chain.FirstTarget());
        EXPECT_EQ(second->GetColorFormat(), ColorFormat::Output);
        EXPECT_EQ(second->GetWidth(), kWidth);
        EXPECT_EQ(second->GetHeight(), kHeight);
        ExpectFullScreenPass(*passes[0], fixture.device->draws[0], second, &fixture.chain.FirstTarget(), LdrPass::GradeLutVignette);
        ExpectFullScreenPass(*passes[1], fixture.device->draws[1], fixture.output.Get(), second, LdrPass::Fxaa);
        // Only the pass into the output takes the caller's clear colour: an intermediate is replaced whole
        EXPECT_NE(passes[0]->pass.clearColor.r, kClearRed);
        EXPECT_EQ(passes[1]->pass.clearColor.r, kClearRed);
        EXPECT_EQ(fixture.device->draws[0].textures[1], settings.grade.lut.Get());
        EXPECT_EQ(fixture.device->draws[1].textures[1], nullptr);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 2u);
        EXPECT_EQ(fixture.device->pipelinesCreated, 2u);
    }

    TEST(LdrChainTest, NoStepOnIsAnErrorThatMakesNoTargetAndNoPipelineAndRecordsNothing) {
        Fixture fixture;
        LdrSettings settings;
        settings.grade.lut = fixture.MakeStrip();
        settings.grade.strength = 0.0f;

        EXPECT_FALSE(LdrChain::AnyStepOn(LdrSettings{}));
        EXPECT_FALSE(LdrChain::AnyStepOn(settings));
        const auto prepared = fixture.Prepare(settings);
        ASSERT_FALSE(prepared.has_value());
        EXPECT_NE(prepared.error().find("no step"), String::npos);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 0u);
        EXPECT_EQ(fixture.device->pipelinesCreated, 0u);
        EXPECT_TRUE(fixture.device->commands.empty());
    }

    TEST(LdrChainTest, ASecondPrepareOfTheSameSizeMakesNothingAndANewSizeMakesTheTargetsAgain) {
        Fixture fixture;
        LdrSettings settings = Fxaa();
        settings.vignette.strength = 1.0f;
        ASSERT_TRUE(fixture.Prepare(settings));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 2u);
        EXPECT_EQ(fixture.device->pipelinesCreated, 2u);

        ASSERT_TRUE(fixture.Prepare(settings));
        fixture.Record();
        ASSERT_TRUE(fixture.Prepare(settings));
        fixture.Record();
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 2u);
        EXPECT_EQ(fixture.device->pipelinesCreated, 2u);

        ASSERT_TRUE(fixture.Prepare(settings, kWidth * 2, kHeight));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 4u);
        EXPECT_EQ(fixture.chain.FirstTarget().GetWidth(), kWidth * 2);
        EXPECT_EQ(fixture.device->pipelinesCreated, 2u);
    }

    TEST(LdrChainTest, AStepGoingOffLetsGoOfTheTargetItNoLongerNeedsAndAllOffLetsGoOfBoth) {
        Fixture fixture;
        LdrSettings both = Fxaa();
        both.vignette.strength = 1.0f;
        ASSERT_TRUE(fixture.Prepare(both));
        ASSERT_EQ(fixture.renderer.colorTargetsMade, 2u);

        // Without the grade the second target is not needed; the first is kept
        ASSERT_TRUE(fixture.Prepare(Fxaa()));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 2u);
        ASSERT_TRUE(fixture.Prepare(both));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 3u);

        ASSERT_FALSE(fixture.Prepare(LdrSettings{}).has_value());
        ASSERT_TRUE(fixture.Prepare(both));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 5u);
        // The pipelines were kept through all of it
        EXPECT_EQ(fixture.device->pipelinesCreated, 2u);
    }

    TEST(LdrChainTest, ReleaseLetsGoOfTheTargetsAndResetOfThePipelinesToo) {
        Fixture fixture;
        ASSERT_TRUE(fixture.Prepare(Fxaa()));
        fixture.chain.Release();
        ASSERT_TRUE(fixture.Prepare(Fxaa()));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 2u);
        EXPECT_EQ(fixture.device->pipelinesCreated, 1u);

        fixture.chain.Reset();
        ASSERT_TRUE(fixture.Prepare(Fxaa()));
        EXPECT_EQ(fixture.device->pipelinesCreated, 2u);
    }

    TEST(LdrChainTest, ValuesOutOfRangeAreClamped) {
        Fixture fixture;
        ASSERT_TRUE(fixture.Prepare(Vignette(7.0f, 3.0f)));
        fixture.Record();
        const GradeConstants high = fixture.device->draws[0].ConstantsAs<GradeConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(high.vignetteStrength, 1.0f);
        EXPECT_EQ(high.vignetteRadius, 1.0f);

        ASSERT_TRUE(fixture.Prepare(Vignette(0.5f, -2.0f)));
        fixture.Record();
        EXPECT_EQ(fixture.device->draws[1].ConstantsAs<GradeConstants>(ConstantsSlot::Frame).vignetteRadius, 0.0f);

        ASSERT_TRUE(fixture.Prepare(Vignette(0.5f, kNaN)));
        fixture.Record();
        EXPECT_EQ(fixture.device->draws[2].ConstantsAs<GradeConstants>(ConstantsSlot::Frame).vignetteRadius, 0.5f);

        ASSERT_TRUE(fixture.Prepare(Vignette(std::numeric_limits<float>::infinity())));
        fixture.Record();
        EXPECT_EQ(fixture.device->draws[3].ConstantsAs<GradeConstants>(ConstantsSlot::Frame).vignetteStrength, 1.0f);

        LdrSettings table;
        table.grade.lut = fixture.MakeStrip();
        table.grade.strength = 4.0f;
        ASSERT_TRUE(fixture.Prepare(table));
        fixture.Record();
        EXPECT_EQ(fixture.device->draws[4].ConstantsAs<GradeConstants>(ConstantsSlot::Frame).lutStrength, 1.0f);
    }

    TEST(LdrChainTest, AVignetteThatIsNotAboveZeroOrNotANumberAndATableThatIsNoStripAreOff) {
        Fixture fixture;
        EXPECT_FALSE(LdrChain::AnyStepOn(Vignette(0.0f)));
        EXPECT_FALSE(LdrChain::AnyStepOn(Vignette(-1.0f)));
        EXPECT_FALSE(LdrChain::AnyStepOn(Vignette(kNaN)));

        for (const auto& [width, height] : {Pair{kLutSize, kLutSize}, Pair{255u, kLutSize}, Pair{4096u, 65u}}) {
            LdrSettings settings;
            settings.grade.lut = fixture.MakeTable(width, height);
            EXPECT_FALSE(LdrChain::AnyStepOn(settings)) << width << " x " << height;
            EXPECT_FALSE(fixture.Prepare(settings).has_value());
        }
        LdrSettings strip;
        strip.grade.lut = fixture.MakeStrip();
        EXPECT_TRUE(LdrChain::AnyStepOn(strip));
        strip.grade.strength = kNaN;
        EXPECT_FALSE(LdrChain::AnyStepOn(strip));
        strip.grade.strength = -0.5f;
        EXPECT_FALSE(LdrChain::AnyStepOn(strip));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 0u);
        EXPECT_EQ(fixture.device->pipelinesCreated, 0u);
    }

    TEST(LdrChainTest, ADeviceThatRefusesAPipelineGivesAnErrorThatNamesTheShaderAndLeavesNoTarget) {
        Fixture fixture;
        fixture.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::fxaa; };
        LdrSettings settings = Fxaa();
        settings.vignette.strength = 1.0f;

        const auto prepared = fixture.Prepare(settings);

        ASSERT_FALSE(prepared.has_value());
        EXPECT_NE(prepared.error().find("Fxaa"), String::npos);
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 0u);
    }

    TEST(LdrChainTest, ARefusedTargetIsTheErrorAndTheTargetThatWasMadeIsLetGoOf) {
        Fixture fixture;
        fixture.renderer.colorTargetLimit = 1;
        LdrSettings settings = Fxaa();
        settings.vignette.strength = 1.0f;

        const auto prepared = fixture.Prepare(settings);

        ASSERT_FALSE(prepared.has_value());
        EXPECT_NE(prepared.error().find("target"), String::npos);
        ASSERT_EQ(fixture.renderer.colorTargetsMade, 1u);

        fixture.renderer.colorTargetLimit = std::numeric_limits<uint32_t>::max();
        ASSERT_TRUE(fixture.Prepare(settings));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 3u);
    }

    TEST(LdrChainTest, AnOutputWithoutASizeIsAnError) {
        Fixture fixture;
        EXPECT_FALSE(fixture.Prepare(Fxaa(), 0, kHeight).has_value());
        EXPECT_FALSE(fixture.Prepare(Fxaa(), kWidth, 0).has_value());
        EXPECT_EQ(fixture.device->pipelinesCreated, 0u);
    }

}  // namespace BECore::Tests
