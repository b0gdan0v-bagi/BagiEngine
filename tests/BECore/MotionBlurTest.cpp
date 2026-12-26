#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/MotionBlur.h>
#include <BECore/Renderer/Render3D/MotionBlurChain.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kWidth = 1600;
        constexpr uint32_t kHeight = 1000;
        constexpr float kFrame = kMotionBlurReferenceInterval;
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kEndless = std::numeric_limits<float>::infinity();

        MotionBlurSettings Blur(float strength, float maxLength = 0.05f) {
            return MotionBlurSettings{strength, maxLength};
        }

        float Length(const Vec2& value) {
            return std::sqrt(value.x * value.x + value.y * value.y);
        }

        /// A picture as PostChain hands it to the chain: the HDR target, the motion and the depth, each written by a pass
        struct Fixture {
            static constexpr uint32_t kPictureWidth = 321;
            static constexpr uint32_t kPictureHeight = 200;

            explicit Fixture(IntrusivePtr<RecordingGpuDevice> gpu = New<RecordingGpuDevice>()) : device(std::move(gpu)) {
                renderer.SetGpuDevice(device);
                Resize(kPictureWidth, kPictureHeight);
            }

            void Resize(uint32_t newWidth, uint32_t newHeight) {
                width = newWidth;
                height = newHeight;
                hdr = renderer.CreateColorTarget(width, height, ColorFormat::Rgba16Float);
                motion = renderer.CreateColorTarget(width, height, ColorFormat::Rgba16Float);
                depth = device->CreateDepthTexture(width, height);
                PassDesc pass;
                pass.depth = PassDepth{depth.Get(), PassLoadOp::Clear, 1.0f};
                pass.target = hdr.Get();
                device->BeginPass(pass);
                device->EndPass();
                pass.depth.reset();
                pass.target = motion.Get();
                device->BeginPass(pass);
                device->EndPass();
            }

            [[nodiscard]] std::expected<void, String> Prepare(const MotionBlurSettings& settings) {
                return chain.Prepare(renderer, *device, width, height, settings);
            }

            IRenderTarget& Record(float interval = kFrame) {
                const SceneDepth scene{depth.Get(), 0.1f, 100.0f, 0.5f, static_cast<float>(width) / static_cast<float>(height)};
                return chain.Record(*device, *hdr, scene, *motion, interval);
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<IRenderTarget> hdr;
            IntrusivePtr<IRenderTarget> motion;
            IntrusivePtr<IGpuDepthTexture> depth;
            uint32_t width = 0;
            uint32_t height = 0;
            MotionBlurChain chain;
        };

    }  // namespace

    TEST(MotionBlurTest, SettingsThatAreNotAboveZeroAreOffAndAnEndlessOneStaysANumber) {
        for (const MotionBlurSettings& settings : {Blur(0.0f), Blur(-1.0f), Blur(kNan), Blur(1.0f, 0.0f), Blur(1.0f, -1.0f), Blur(1.0f, kNan)}) {
            EXPECT_FALSE(IsMotionBlurOn(settings));
            const MotionBlurShutter shutter = MakeMotionBlurShutter(settings, kWidth, kHeight, kFrame);
            EXPECT_EQ(Length(HalfStreak(Vec2{0.1f, 0.1f}, shutter)), 0.0f);
        }
        for (const float interval : {kFrame, 1.0e-30f, kEndless}) {
            const MotionBlurShutter shutter = MakeMotionBlurShutter(Blur(kEndless, kEndless), kWidth, kHeight, interval);
            EXPECT_TRUE(std::isfinite(Length(HalfStreak(Vec2{0.5f, 0.5f}, shutter)))) << interval;
            EXPECT_TRUE(std::isfinite(Length(HalfStreak(Vec2{0.0f, 0.0f}, shutter)))) << interval;
        }
    }

    TEST(MotionBlurTest, AtTheReferenceIntervalTheStreakOfStrengthOneIsWhatMoved) {
        const MotionBlurShutter shutter = MakeMotionBlurShutter(Blur(1.0f), kWidth, kHeight, kFrame);

        const Vec2 half = HalfStreak(Vec2{0.01f, -0.02f}, shutter);

        EXPECT_FLOAT_EQ(2.0f * half.x, 0.01f * kWidth);
        EXPECT_FLOAT_EQ(2.0f * half.y, -0.02f * kHeight);
        const Vec2 halved = HalfStreak(Vec2{0.01f, -0.02f}, MakeMotionBlurShutter(Blur(0.5f), kWidth, kHeight, kFrame));
        EXPECT_FLOAT_EQ(halved.x, 0.5f * half.x);
        EXPECT_FLOAT_EQ(halved.y, 0.5f * half.y);
    }

    TEST(MotionBlurTest, HalfTheMotionInHalfTheTimeLeavesTheSameStreak) {
        const Vec2 whole = HalfStreak(Vec2{0.012f, 0.008f}, MakeMotionBlurShutter(Blur(1.0f), kWidth, kHeight, kFrame));
        const Vec2 fast = HalfStreak(Vec2{0.006f, 0.004f}, MakeMotionBlurShutter(Blur(1.0f), kWidth, kHeight, 0.5f * kFrame));

        EXPECT_FLOAT_EQ(fast.x, whole.x);
        EXPECT_FLOAT_EQ(fast.y, whole.y);
    }

    TEST(MotionBlurTest, AnIntervalThatSaysNothingCountsAsTheReferenceOne) {
        const MotionBlurShutter reference = MakeMotionBlurShutter(Blur(1.0f), kWidth, kHeight, kFrame);
        for (const float interval : {0.0f, -1.0f, kNan}) {
            const MotionBlurShutter shutter = MakeMotionBlurShutter(Blur(1.0f), kWidth, kHeight, interval);
            EXPECT_EQ(shutter.motionToPixels.x, reference.motionToPixels.x) << interval;
            EXPECT_EQ(shutter.motionToPixels.y, reference.motionToPixels.y) << interval;
        }
    }

    TEST(MotionBlurTest, AStreakIsCutToItsShareOfTheHeightAndThatShareToTheCap) {
        const MotionBlurShutter shutter = MakeMotionBlurShutter(Blur(1.0f, 0.02f), kWidth, kHeight, kFrame);

        const Vec2 half = HalfStreak(Vec2{0.3f, 0.3f}, shutter);

        EXPECT_FLOAT_EQ(Length(half), 0.5f * 0.02f * kHeight);
        EXPECT_FLOAT_EQ(half.y / half.x, static_cast<float>(kHeight) / static_cast<float>(kWidth));
        EXPECT_FLOAT_EQ(MakeMotionBlurShutter(Blur(1.0f, 5.0f), kWidth, kHeight, kFrame).maxHalfLength, 0.5f * kMaxMotionBlurLength * kHeight);
    }

    TEST(MotionBlurTest, WhatHadNoPlaceOnThePreviousPictureLeavesNoStreak) {
        const MotionBlurShutter shutter = MakeMotionBlurShutter(Blur(1.0f), kWidth, kHeight, kFrame);

        EXPECT_EQ(Length(HalfStreak(Vec2{kOffPictureMotion, kOffPictureMotion}, shutter)), 0.0f);
        EXPECT_GT(Length(HalfStreak(Vec2{kOffPictureMotion, 0.0f}, shutter)), 0.0f);
    }

    TEST(MotionBlurTest, ATileIsTheLongestHalfStreakInWholePixelsAndTheTilesCoverThePicture) {
        EXPECT_EQ(MakeMotionBlurShutter(Blur(1.0f, 0.05f), kWidth, kHeight, kFrame).tileSize, 25u);
        EXPECT_EQ(MakeMotionBlurShutter(Blur(1.0f, 0.05f), kWidth, 1010, kFrame).tileSize, 26u);  // a half streak of 25.25
        EXPECT_EQ(MakeMotionBlurShutter(Blur(1.0f, 0.001f), 8, 8, kFrame).tileSize, 1u);
        EXPECT_EQ(MotionBlurTileCount(1600, 25), 64u);
        EXPECT_EQ(MotionBlurTileCount(1601, 25), 65u);
        EXPECT_EQ(MotionBlurTileCount(3, 25), 1u);
    }

    TEST(MotionBlurTest, FourPassesGoThroughTheTilesIntoATargetOfThePicturesSize) {
        Fixture fixture;
        ASSERT_TRUE(fixture.Prepare(Blur(1.0f, 0.1f)));  // a tile of 10 pixels: 33 x 20 of them
        const uint32_t targets = fixture.renderer.colorTargetsMade;

        const IRenderTarget& blurred = fixture.Record(0.5f * kFrame);

        EXPECT_TRUE(fixture.device->errors.empty()) << fixture.device->errors.front().c_str();
        ASSERT_EQ(fixture.device->draws.size(), 4u);
        const Vector<RecordedDraw>& draws = fixture.device->draws;
        EXPECT_EQ(draws[0].pipeline->GetDesc().shader, ShaderIds::motionBlurTileX);
        EXPECT_EQ(draws[1].pipeline->GetDesc().shader, ShaderIds::motionBlurTileY);
        EXPECT_EQ(draws[2].pipeline->GetDesc().shader, ShaderIds::motionBlurNeighbors);
        EXPECT_EQ(draws[3].pipeline->GetDesc().shader, ShaderIds::motionBlurGather);
        EXPECT_EQ(draws[0].viewport.w, 33.0f);
        EXPECT_EQ(draws[0].viewport.h, 200.0f);
        for (const size_t tiles : {size_t{1}, size_t{2}}) {
            EXPECT_EQ(draws[tiles].viewport.w, 33.0f);
            EXPECT_EQ(draws[tiles].viewport.h, 20.0f);
        }
        EXPECT_EQ(draws[3].viewport.w, 321.0f);
        EXPECT_EQ(draws[3].viewport.h, 200.0f);
        EXPECT_EQ(targets, 2u + 4u);

        // The tiles come from the motion, the picture that is read is left as it was
        EXPECT_EQ(draws[0].targetTextures[0], fixture.motion.Get());
        EXPECT_EQ(draws[3].targetTextures[0], fixture.hdr.Get());
        EXPECT_EQ(draws[3].targetTextures[2], fixture.motion.Get());
        EXPECT_EQ(draws[3].depthTextures[3], fixture.depth.Get());
        const auto passes = fixture.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_GE(passes.size(), 4u);
        EXPECT_EQ(passes.back()->pass.target, &blurred);
        EXPECT_NE(&blurred, fixture.hdr.Get());

        const MotionBlurConstants constants = draws[3].ConstantsAs<MotionBlurConstants>(ConstantsSlot::Frame);
        const MotionBlurShutter shutter = MakeMotionBlurShutter(Blur(1.0f, 0.1f), 321, 200, 0.5f * kFrame);
        EXPECT_EQ(constants.motionToPixels.x, shutter.motionToPixels.x);
        EXPECT_EQ(constants.maxHalfLength, 10.0f);
        EXPECT_EQ(constants.tileSize, 10.0f);
        EXPECT_EQ(constants.tileTexelSize.x, 1.0f / 33.0f);
        EXPECT_EQ(constants.camera.texelSize.y, 1.0f / 200.0f);
    }

    TEST(MotionBlurTest, TheTargetsAreMadeAgainOnlyWhenThePictureOrTheTileChanges) {
        Fixture fixture;
        ASSERT_TRUE(fixture.Prepare(Blur(1.0f)));
        uint32_t targets = fixture.renderer.colorTargetsMade;
        ASSERT_TRUE(fixture.Prepare(Blur(0.3f)));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, targets);

        ASSERT_TRUE(fixture.Prepare(Blur(1.0f, 0.1f)));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, targets + 4);

        fixture.Resize(64, 48);
        targets = fixture.renderer.colorTargetsMade;
        ASSERT_TRUE(fixture.Prepare(Blur(1.0f, 0.1f)));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, targets + 4);
        EXPECT_EQ(fixture.device->pipelinesCreated, 4u);
    }

    TEST(MotionBlurTest, SettingsThatAreOffAndARefusedPipelineOrTargetSayWhyAndRecordNothing) {
        Fixture fixture;
        EXPECT_FALSE(fixture.Prepare(Blur(0.0f)));
        fixture.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::motionBlurNeighbors; };
        EXPECT_FALSE(fixture.Prepare(Blur(1.0f)));
        fixture.device->refusePipeline = {};
        fixture.renderer.colorTargetLimit = fixture.renderer.colorTargetsMade + 2;  // two of the four
        EXPECT_FALSE(fixture.Prepare(Blur(1.0f)));
        EXPECT_TRUE(fixture.device->draws.empty());

        fixture.renderer.colorTargetLimit = std::numeric_limits<uint32_t>::max();
        EXPECT_TRUE(fixture.Prepare(Blur(1.0f)));
    }

    TEST(MotionBlurTest, ASteadyPictureAllocatesNothing) {
        Fixture fixture(New<QuietFrameDevice>());
        const auto picture = [&fixture] {
            ASSERT_TRUE(fixture.Prepare(Blur(1.0f)));
            fixture.Record();
        };
        picture();

        ExpectNoAllocations([&] {
            picture();
            picture();
        });
    }

}  // namespace BECore::Tests
