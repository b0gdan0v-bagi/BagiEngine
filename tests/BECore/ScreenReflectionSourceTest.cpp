#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/ScreenReflectionSource.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kWidth = 320;
        constexpr uint32_t kHeight = 200;
        constexpr size_t kHalvings = kScreenReflectionBlurLevels;

        struct Fixture {
            Fixture() {
                device = New<RecordingGpuDevice>();
                renderer.SetGpuDevice(device);
            }

            /// What Renderer3D does before the source: the lit pass writes the HDR target
            void MakeHdr(uint32_t width = kWidth, uint32_t height = kHeight) {
                hdr = renderer.CreateColorTarget(width, height, ColorFormat::Rgba16Float);
                PassDesc pass;
                pass.target = hdr.Get();
                device->BeginPass(pass);
                device->EndPass();
            }

            [[nodiscard]] std::expected<void, String> Prepare(uint32_t width = kWidth, uint32_t height = kHeight) {
                return source.Prepare(renderer, *device, width, height);
            }

            /// Every BeginPass but the first, which is the lit pass of MakeHdr()
            [[nodiscard]] Vector<const GpuCommand*> SourcePasses() const {
                Vector<const GpuCommand*> all = device->CommandsOf(GpuCommandKind::BeginPass);
                all.erase(all.begin());
                return all;
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            ScreenReflectionSource source;
            IntrusivePtr<IRenderTarget> hdr;
        };

        bool Overlap(const Rect& a, const Rect& b) {
            return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
        }

        bool Holds(const Rect& outer, const Rect& inner) {
            return inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.w <= outer.x + outer.w && inner.y + inner.h <= outer.y + outer.h;
        }

        void ExpectRect(const Rect& actual, const Rect& expected, size_t at) {
            EXPECT_EQ(actual.x, expected.x) << at;
            EXPECT_EQ(actual.y, expected.y) << at;
            EXPECT_EQ(actual.w, expected.w) << at;
            EXPECT_EQ(actual.h, expected.h) << at;
        }

    }  // namespace

    TEST(ScreenReflectionSourceTest, EachHalvingReadsTheOneBeforeItAndTheAtlasTakesThePictureAndEveryHalvingIntoItsTile) {
        Fixture fixture;
        fixture.MakeHdr();
        ASSERT_TRUE(fixture.Prepare());
        fixture.source.Record(*fixture.device, *fixture.hdr);

        ASSERT_TRUE(fixture.device->errors.empty()) << fixture.device->errors.front().c_str();
        const Vector<const GpuCommand*> passes = fixture.SourcePasses();
        const Vector<RecordedDraw>& draws = fixture.device->draws;
        ASSERT_EQ(passes.size(), kHalvings + 1);
        ASSERT_EQ(draws.size(), 2 * kHalvings + 1);

        const IRenderTarget* source = fixture.hdr.Get();
        const Array<uint32_t, kHalvings> widths{160, 80, 40, 20};
        const Array<uint32_t, kHalvings> heights{100, 50, 25, 12};
        for (size_t i = 0; i < kHalvings; ++i) {
            const IRenderTarget* const target = passes[i]->pass.target;
            ASSERT_NE(target, nullptr) << i;
            EXPECT_EQ(draws[i].pipeline->GetDesc().shader, ShaderIds::screenReflectionDownsample) << i;
            EXPECT_EQ(draws[i].targetTextures[0], source) << i;
            EXPECT_EQ(target->GetWidth(), widths[i]) << i;
            EXPECT_EQ(target->GetHeight(), heights[i]) << i;
            EXPECT_EQ(target->GetColorFormat(), ColorFormat::Rgba16Float) << i;
            EXPECT_FALSE(passes[i]->pass.depth.has_value()) << i;
            const auto constants = draws[i].ConstantsAs<ScreenReflectionSourceConstants>(ConstantsSlot::Frame);
            EXPECT_EQ(constants.texelSize.x, 1.0f / static_cast<float>(source->GetWidth())) << i;
            EXPECT_EQ(constants.texelSize.y, 1.0f / static_cast<float>(source->GetHeight())) << i;
            source = target;
        }

        const IRenderTarget* const atlas = passes[kHalvings]->pass.target;
        ASSERT_EQ(atlas, &fixture.source.GetAtlas());
        EXPECT_EQ(atlas->GetWidth(), 480u);
        EXPECT_EQ(atlas->GetHeight(), 200u);
        const Array<Rect, kHalvings + 1> tiles{Rect(0, 0, 320, 200), Rect(320, 0, 160, 100), Rect(320, 100, 80, 50), Rect(320, 150, 40, 25), Rect(320, 175, 20, 12)};
        for (size_t level = 0; level <= kHalvings; ++level) {
            const RecordedDraw& draw = draws[kHalvings + level];
            EXPECT_EQ(draw.pipeline->GetDesc().shader, ShaderIds::screenReflectionCopy) << level;
            EXPECT_EQ(draw.targetTextures[0], level == 0 ? fixture.hdr.Get() : passes[level - 1]->pass.target) << level;
            ExpectRect(draw.viewport, tiles[level], level);
            ExpectRect(draw.scissor, tiles[level], level);
        }
    }

    TEST(ScreenReflectionSourceTest, TheTilesOfASmallOrAnOddPictureStayApartAndInsideTheAtlas) {
        const Array<Array<uint32_t, 2>, 5> sizes{{{1u, 1u}, {2u, 7u}, {15u, 9u}, {321u, 201u}, {1920u, 1u}}};
        for (const auto& [width, height] : sizes) {
            Fixture fixture;
            fixture.MakeHdr(width, height);
            ASSERT_TRUE(fixture.Prepare(width, height)) << width << 'x' << height;
            fixture.source.Record(*fixture.device, *fixture.hdr);
            EXPECT_TRUE(fixture.device->errors.empty()) << width << 'x' << height;

            const Rect atlas = ScreenReflectionSource::GetAtlasRect(width, height);
            for (uint32_t level = 0; level <= kScreenReflectionBlurLevels; ++level) {
                const Rect tile = ScreenReflectionSource::GetTile(width, height, level);
                EXPECT_GE(std::min(tile.w, tile.h), 1.0f) << width << 'x' << height << ' ' << level;
                EXPECT_TRUE(Holds(atlas, tile)) << width << 'x' << height << ' ' << level;
                for (uint32_t other = 0; other < level; ++other) {
                    EXPECT_FALSE(Overlap(tile, ScreenReflectionSource::GetTile(width, height, other))) << width << 'x' << height << ' ' << level << ' ' << other;
                }
            }
        }
    }

    TEST(ScreenReflectionSourceTest, TheSameSizeMakesNothingAgainAndANewSizeOrAReleaseMakesTheTargetsButNotThePipelines) {
        Fixture fixture;
        ASSERT_TRUE(fixture.Prepare());
        const uint32_t first = fixture.renderer.colorTargetsMade;
        EXPECT_EQ(first, kHalvings + 1);
        const uint32_t pipelines = fixture.device->pipelinesCreated;

        ASSERT_TRUE(fixture.Prepare());
        EXPECT_EQ(fixture.renderer.colorTargetsMade, first);

        ASSERT_TRUE(fixture.Prepare(kWidth * 2, kHeight));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 2 * first);

        fixture.source.Release();
        ASSERT_TRUE(fixture.Prepare(kWidth * 2, kHeight));
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 3 * first);
        EXPECT_EQ(fixture.device->pipelinesCreated, pipelines);
    }

    TEST(ScreenReflectionSourceTest, ARefusedTargetIsReportedAndTheNextPrepareStartsOver) {
        Fixture fixture;
        fixture.renderer.colorTargetLimit = 2;

        const auto prepared = fixture.Prepare();
        ASSERT_FALSE(prepared.has_value());
        EXPECT_NE(prepared.error().find("target"), String::npos);
        EXPECT_TRUE(fixture.device->commands.empty());

        fixture.renderer.colorTargetLimit = 100;
        ASSERT_TRUE(fixture.Prepare());
        EXPECT_EQ(fixture.renderer.colorTargetsMade, 2 + kHalvings + 1);
    }

    TEST(ScreenReflectionSourceTest, ARefusedPipelineADeviceWithoutTheFloatFormatAndAnEmptyPictureAreErrorsThatMakeNoTarget) {
        Fixture fixture;
        fixture.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == ShaderIds::screenReflectionDownsample; };
        const auto refused = fixture.Prepare();
        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().find("ScreenReflectionDownsample"), String::npos);

        fixture.device->refusePipeline = {};
        EXPECT_FALSE(fixture.Prepare(0, kHeight));
        fixture.device->supportsRgba16Float = false;
        EXPECT_FALSE(fixture.Prepare());

        EXPECT_EQ(fixture.renderer.colorTargetsMade, 0u);
        EXPECT_TRUE(fixture.device->commands.empty());
    }

}  // namespace BECore::Tests
