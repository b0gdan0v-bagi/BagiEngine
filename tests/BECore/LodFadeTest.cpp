#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/LodFade.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 4;

        /// Per noise value of the pattern, how many of @p sets keep a copy of size @p size at @p distance
        Array<uint32_t, kSide * kSide> Keepers(Span<const LodFadeBorders> sets, float distance, float size) {
            Array<uint32_t, kSide * kSide> keepers{};
            for (const LodFadeBorders& borders : sets) {
                const LodFadeShares shares = ComputeLodFadeShares(borders, distance, size);
                for (uint32_t y = 0; y < kSide; ++y) {
                    for (uint32_t x = 0; x < kSide; ++x) {
                        keepers[y * kSide + x] += shares.Keeps(LodFadeNoise(x, y)) ? 1 : 0;
                    }
                }
            }
            return keepers;
        }

        /// Three levels of one model that meet at @p first and @p second and end at the draw distance @p end
        Array<LodFadeBorders, 3> Levels(float first, float second, float end) {
            const float start = end * (1.0f - kLodFadeEndShare);
            return {LodFadeBorders{0.0f, first, start, end}, LodFadeBorders{first, second, start, end}, LodFadeBorders{second, 0.0f, start, end}};
        }

    }  // namespace

    TEST(LodFadeTest, LevelsThatNameOneBorderShareEveryPixelAtEveryDistance) {
        // Bands apart, and bands that overlap
        for (const float second : {30.0f, 10.5f}) {
            SCOPED_TRACE(second);
            const Array<LodFadeBorders, 3> levels = Levels(10.0f, second, 100.0f);
            const LodFadeBorders whole{0.0f, 0.0f, 100.0f * (1.0f - kLodFadeEndShare), 100.0f};
            for (const float size : {0.5f, 1.0f, 2.5f}) {
                for (float distance = 0.0f; distance < 110.0f; distance += 0.05f) {
                    // What the levels keep between them is what one set of the whole model would
                    const auto together = Keepers({levels.data(), levels.size()}, distance, size);
                    const auto alone = Keepers({&whole, 1}, distance, size);
                    for (size_t pixel = 0; pixel < together.size(); ++pixel) {
                        ASSERT_EQ(together[pixel], alone[pixel]) << "size " << size << ", distance " << distance << ", pixel " << pixel;
                    }
                }
            }
        }
    }

    TEST(LodFadeTest, ACopySwitchesOverTheBandAroundABorderTimesItsSize) {
        const LodFadeBorders near{.nearBorder = 10.0f};
        EXPECT_FLOAT_EQ(ComputeLodFadeShares(near, 8.9f, 1.0f).in, 0.0f);
        EXPECT_NEAR(ComputeLodFadeShares(near, 10.0f, 1.0f).in, 0.5f, 1e-5f);
        EXPECT_FLOAT_EQ(ComputeLodFadeShares(near, 11.1f, 1.0f).in, 1.0f);
        EXPECT_NEAR(ComputeLodFadeShares(near, 20.0f, 2.0f).in, 0.5f, 1e-5f);
        EXPECT_FLOAT_EQ(ComputeLodFadeShares(near, 20.0f, 2.0f).out, 0.0f);

        const LodFadeBorders far{.farBorder = 10.0f};
        EXPECT_NEAR(ComputeLodFadeShares(far, 5.0f, 0.5f).out, 0.5f, 1e-5f);
        EXPECT_FLOAT_EQ(ComputeLodFadeShares(far, 5.0f, 0.5f).in, 1.0f);

        // The draw distance is in metres for every size
        const LodFadeBorders end{.endStart = 90.0f, .end = 100.0f};
        for (const float size : {0.1f, 1.0f, 10.0f}) {
            SCOPED_TRACE(size);
            EXPECT_FLOAT_EQ(ComputeLodFadeShares(end, 89.0f, size).out, 0.0f);
            EXPECT_NEAR(ComputeLodFadeShares(end, 95.0f, size).out, 0.5f, 1e-5f);
            EXPECT_FLOAT_EQ(ComputeLodFadeShares(end, 101.0f, size).out, 1.0f);
        }
    }

    TEST(LodFadeTest, ACopyWithoutBordersKeepsEveryPixel) {
        const LodFadeShares shares = ComputeLodFadeShares({}, 1000.0f, 1.0f);
        EXPECT_FLOAT_EQ(shares.in, 1.0f);
        EXPECT_FLOAT_EQ(shares.out, 0.0f);
        for (uint32_t y = 0; y < kSide; ++y) {
            for (uint32_t x = 0; x < kSide; ++x) {
                EXPECT_TRUE(shares.Keeps(LodFadeNoise(x, y)));
            }
        }
    }

    TEST(LodFadeTest, ThePatternHasEveryValueOnceAndRepeats) {
        Array<bool, kSide * kSide> seen{};
        for (uint32_t y = 0; y < kSide; ++y) {
            for (uint32_t x = 0; x < kSide; ++x) {
                const float noise = LodFadeNoise(x, y);
                EXPECT_GT(noise, 0.0f);
                EXPECT_LT(noise, 1.0f);
                const auto rank = static_cast<uint32_t>(noise * static_cast<float>(kSide * kSide));
                EXPECT_FALSE(seen[rank]);
                seen[rank] = true;
                EXPECT_FLOAT_EQ(LodFadeNoise(x + kSide, y + 3 * kSide), noise);
            }
        }
    }

    TEST(LodFadeTest, ABorderIsWhereTheCopyHasThatSizeOnScreen) {
        Camera3D camera;
        camera.fovYRadians = 0.9f;
        const float tanHalfFovY = std::tan(camera.fovYRadians * 0.5f);
        const LodFade fade{.radius = 2.0f, .nearScreenSize = 0.25f, .farScreenSize = 0.05f, .drawDistance = 200.0f};
        const LodFadeBorders borders = MakeLodFadeBorders(fade, tanHalfFovY);
        const Vec3 away{0.0f, 0.0f, -1.0f};
        EXPECT_NEAR(camera.ScreenSize(camera.position + away * borders.nearBorder, fade.radius), fade.nearScreenSize, 1e-5f);
        EXPECT_NEAR(camera.ScreenSize(camera.position + away * borders.farBorder, fade.radius), fade.farScreenSize, 1e-5f);
        EXPECT_FLOAT_EQ(borders.end, 200.0f);
        EXPECT_FLOAT_EQ(borders.endStart, 200.0f * (1.0f - kLodFadeEndShare));
    }

    TEST(LodFadeTest, WhatIsNoNumberAboveZeroIsNoBorder) {
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        for (const float value : {0.0f, -1.0f, kNan, kInfinity}) {
            SCOPED_TRACE(value);
            const LodFadeBorders borders = MakeLodFadeBorders(LodFade{.radius = 1.0f, .nearScreenSize = value, .farScreenSize = value, .drawDistance = value}, 1.0f);
            EXPECT_FLOAT_EQ(borders.nearBorder, 0.0f);
            EXPECT_FLOAT_EQ(borders.farBorder, 0.0f);
            EXPECT_FLOAT_EQ(borders.end, 0.0f);
        }
    }

    TEST(LodFadeTest, TheTwoCodesOfAPairOfInstancesDecodeToOneThreshold) {
        // Not on the grid of the screen pattern, and tiny: the values that a rounding of its own for each direction would split
        for (const float share : {1e-7f, 0.1f, 0.3f, 1.0f / 3.0f, 0.7f, 0.999f, 1.0f}) {
            SCOPED_TRACE(share);
            const LodFadeShares incoming = DecodeInstanceFade(EncodeInstanceFade(share));
            const LodFadeShares outgoing = DecodeInstanceFade(EncodeInstanceFade(-share));
            EXPECT_EQ(incoming.in, outgoing.out);
            EXPECT_NEAR(incoming.in, share, 1e-6f);
            EXPECT_EQ(incoming.out, 0.0f);
            EXPECT_EQ(outgoing.in, 1.0f);
            EXPECT_LT(EncodeInstanceFade(share), 0.0f);
            EXPECT_LT(EncodeInstanceFade(-share), 0.0f);
        }
    }

    TEST(LodFadeTest, TheDataOfACopyOfAFadingSetNamesItsRootAndSizeBesideTheBend) {
        InstanceData data;
        InstanceBatches::Bend(data, 0.5f, Vec3{1.0f, 2.0f, 3.0f}, 0.75f);
        data.params.w = 4.0f;  // local lights, which such a copy takes none of
        InstanceBatches::Fade(data, Vec3{1.0f, 2.0f, 3.0f}, 1.5f);
        EXPECT_FLOAT_EQ(data.lights.x, 1.0f);
        EXPECT_FLOAT_EQ(data.lights.y, 2.0f);
        EXPECT_FLOAT_EQ(data.lights.z, 3.0f);
        EXPECT_FLOAT_EQ(data.lights.w, 0.75f);
        EXPECT_FLOAT_EQ(data.params.x, 1.5f);
        EXPECT_FLOAT_EQ(data.params.w, 0.0f);
        EXPECT_FLOAT_EQ(data.pbr.w, 0.5f);

        InstanceBatches::Fade(data, Vec3{}, 0.0f);
        EXPECT_FLOAT_EQ(data.params.x, 1.0f);
    }

}  // namespace BECore::Tests
