#include <BECore/Terrain/HeightField.h>
#include <BECore/Terrain/TerrainShaping.h>
#include <Common/Require.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // A tile of 16 x 16 metres with a sample every 2 m: sample (4, 4) is its middle
        constexpr uint32_t kSide = 9;
        constexpr Vec2 kSize{16.0f, 16.0f};
        constexpr float kMin = -10.0f;
        constexpr float kMax = 10.0f;
        constexpr float kTolerance = 1e-3f;

        uint16_t Raw(const Vector<uint8_t>& bytes, uint32_t column, uint32_t row) {
            const size_t at = (size_t{row} * kSide + column) * 2;
            return static_cast<uint16_t>(bytes[at] | (bytes[at + 1] << 8));
        }

        float Height(const Vector<uint8_t>& bytes, uint32_t column, uint32_t row) {
            return kMin + static_cast<float>(Raw(bytes, column, row)) / kMaxRawHeightSample * (kMax - kMin);
        }

        ShapedTerrain Shape(const Vector<uint8_t>& bytes, const Vector<TerrainShape>& shapes) {
            const std::expected<ShapedTerrain, String> shaped = ShapeTerrain({bytes.data(), bytes.size()}, kSize, kMin, kMax, {shapes.data(), shapes.size()});
            EXPECT_TRUE(shaped.has_value()) << (shaped ? "" : shaped.error().c_str());
            return shaped.value_or(ShapedTerrain{});
        }

        Vector<uint8_t> Ground(float height) {
            return Shape(Require(MakeFlatR16(kSide)), {TerrainLevel{height}}).bytes;
        }

    }  // namespace

    TEST(TerrainShapingTest, AFlatMapIsOneOfItsSideAtTheLowestHeight) {
        const std::expected<Vector<uint8_t>, String> flat = MakeFlatR16(kSide);
        ASSERT_TRUE(flat.has_value());
        EXPECT_EQ(*flat, Vector<uint8_t>(size_t{kSide} * kSide * 2, 0));
        EXPECT_EQ(FindR16Side({flat->data(), flat->size()}).value_or(0), kSide);

        EXPECT_FALSE(FindR16Side({flat->data(), flat->size() - 1}).has_value());
        EXPECT_FALSE(FindR16Side({flat->data(), 8 * 8 * 2}).has_value());
        EXPECT_FALSE(MakeFlatR16(8).has_value());
        EXPECT_FALSE(MakeFlatR16(8193).has_value());
    }

    TEST(TerrainShapingTest, LevelWritesTheNearestSampleToTheHeight) {
        const ShapedTerrain shaped = Shape(Require(MakeFlatR16(kSide)), {TerrainLevel{2.5f}});

        const auto expected = static_cast<uint16_t>(std::lround((2.5 - kMin) / (kMax - kMin) * 65535.0));
        EXPECT_EQ(Raw(shaped.bytes, 0, 0), expected);
        EXPECT_EQ(Raw(shaped.bytes, 8, 8), expected);
        EXPECT_EQ(shaped.side, kSide);
        EXPECT_EQ(shaped.clipped, 0u);
        EXPECT_NEAR(shaped.lowest, 2.5f, kTolerance);
        EXPECT_NEAR(shaped.highest, 2.5f, kTolerance);
    }

    TEST(TerrainShapingTest, ASampleNoOperationChangesKeepsItsBytes) {
        Vector<uint8_t> bytes = Require(MakeFlatR16(kSide));
        for (size_t i = 0; i < bytes.size(); ++i) {
            bytes[i] = static_cast<uint8_t>(i * 37 + 11);
        }
        // So far from 0 that a float holds fewer heights than the file
        const Vector<TerrainShape> shapes{TerrainHill{0.0f, 0.0f, 3.0f, 0.5f}};
        const std::expected<ShapedTerrain, String> shaped = ShapeTerrain({bytes.data(), bytes.size()}, kSize, 100000.0f, 100001.0f, {shapes.data(), shapes.size()});

        ASSERT_TRUE(shaped.has_value());
        for (uint32_t row = 0; row < kSide; ++row) {
            for (uint32_t column = 0; column < kSide; ++column) {
                if (std::hypot(static_cast<float>(column) - 4.0f, static_cast<float>(row) - 4.0f) >= 1.5f) {
                    EXPECT_EQ(Raw(shaped->bytes, column, row), Raw(bytes, column, row)) << column << " " << row;
                }
            }
        }
        EXPECT_EQ(Shape(bytes, {}).bytes, bytes);
    }

    TEST(TerrainShapingTest, AHillIsHighestInItsMiddleAndGoneAtItsRadius) {
        const Vector<uint8_t> ground = Ground(0.0f);

        const ShapedTerrain shaped = Shape(ground, {TerrainHill{2.0f, 0.0f, 4.0f, 5.0f}});

        EXPECT_NEAR(Height(shaped.bytes, 5, 4), 5.0f, kTolerance);
        EXPECT_NEAR(Height(shaped.bytes, 6, 4), 5.0f * 0.5625f, kTolerance) << "half way out";
        EXPECT_EQ(Raw(shaped.bytes, 7, 4), Raw(ground, 7, 4)) << "at the radius";
        EXPECT_EQ(Raw(shaped.bytes, 0, 0), Raw(ground, 0, 0));
        EXPECT_NEAR(shaped.highest, 5.0f, kTolerance);

        EXPECT_NEAR(Height(Shape(ground, {TerrainHill{2.0f, 0.0f, 4.0f, -5.0f}}).bytes, 5, 4), -5.0f, kTolerance) << "a hollow";
    }

    TEST(TerrainShapingTest, AFlatPlaceIsLevelToItsRadiusAndBlendsBackBeyond) {
        const Vector<uint8_t> ground = Ground(-2.0f);

        const ShapedTerrain shaped = Shape(ground, {TerrainFlat{0.0f, 0.0f, 2.0f, 4.0f, 6.0f}});

        EXPECT_NEAR(Height(shaped.bytes, 4, 4), 6.0f, kTolerance);
        EXPECT_NEAR(Height(shaped.bytes, 5, 4), 6.0f, kTolerance) << "at the radius";
        EXPECT_NEAR(Height(shaped.bytes, 6, 4), 2.0f, kTolerance) << "half way over the blend";
        EXPECT_EQ(Raw(shaped.bytes, 7, 4), Raw(ground, 7, 4)) << "where the blend ends";
        EXPECT_EQ(Raw(shaped.bytes, 8, 8), Raw(ground, 8, 8));
    }

    TEST(TerrainShapingTest, ARoadCutsItsBedIntoTheFile) {
        const Vector<uint8_t> ground = Ground(0.0f);
        TerrainStrip road;
        road.points = {{-8.0f, 3.0f, 0.0f}, {8.0f, 3.0f, 0.0f}};
        road.width = 2.0f;
        road.depth = 1.0f;
        road.shoulder = 0.0f;

        const ShapedTerrain shaped = Shape(ground, {road});

        EXPECT_NEAR(Height(shaped.bytes, 0, 4), 2.0f, kTolerance);
        EXPECT_NEAR(Height(shaped.bytes, 8, 4), 2.0f, kTolerance);
        EXPECT_EQ(Raw(shaped.bytes, 4, 0), Raw(ground, 4, 0));
        EXPECT_EQ(Raw(shaped.bytes, 4, 8), Raw(ground, 4, 8));
    }

    TEST(TerrainShapingTest, WhatLeavesTheRangeIsHeldAtItsEndAndCounted) {
        const Vector<uint8_t> ground = Ground(0.0f);

        const ShapedTerrain above = Shape(ground, {TerrainLevel{100.0f}});
        EXPECT_EQ(above.clipped, kSide * kSide);
        EXPECT_EQ(Raw(above.bytes, 3, 3), 65535);
        EXPECT_NEAR(above.highest, kMax, kTolerance);

        EXPECT_EQ(Shape(ground, {TerrainHill{0.0f, 0.0f, 1.0f, -100.0f}}).clipped, 1u);
        EXPECT_EQ(Shape(ground, {TerrainLevel{kMax}}).clipped, 0u);
        EXPECT_EQ(Shape(ground, {TerrainLevel{100.0f}, TerrainLevel{1.0f}}).clipped, 0u) << "the range holds what the operations leave, not their steps";
    }

    TEST(TerrainShapingTest, NoiseIsOfItsSeedAndNeighboursThatGiveTheirPlacesAgreeOnTheBorder) {
        const Vector<uint8_t> ground = Ground(0.0f);
        const TerrainNoise west{3.0f, 5.0f, 7, -8.0f, 24.0f};
        TerrainNoise east = west;
        east.offsetX = 8.0f;

        const ShapedTerrain westward = Shape(ground, {west});
        const ShapedTerrain eastward = Shape(ground, {east});

        for (uint32_t row = 0; row < kSide; ++row) {
            EXPECT_EQ(Raw(westward.bytes, 8, row), Raw(eastward.bytes, 0, row)) << row;
        }
        EXPECT_NE(westward.bytes, eastward.bytes);
        EXPECT_GE(westward.lowest, -3.0f - kTolerance);
        EXPECT_LE(westward.highest, 3.0f + kTolerance);
        EXPECT_GT(westward.highest - westward.lowest, 1.0f);
        EXPECT_EQ(Shape(ground, {west}).bytes, westward.bytes);
        TerrainNoise other = west;
        other.seed = 8;
        EXPECT_NE(Shape(ground, {other}).bytes, westward.bytes);
    }

    TEST(TerrainShapingTest, AParameterOutOfItsDomainRefusesTheWholeCall) {
        const Vector<uint8_t> ground = Ground(0.0f);
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float infinity = std::numeric_limits<float>::infinity();
        TerrainStrip onePoint;
        onePoint.points = {{0.0f, 0.0f, 0.0f}};
        const Vector<TerrainShape> faulty{
            TerrainLevel{nan},
            TerrainLevel{infinity},
            TerrainNoise{-1.0f, 4.0f},
            TerrainNoise{1.0f, 0.0f},
            TerrainNoise{1.0f, 4.0f, 0, nan},
            TerrainHill{0.0f, 0.0f, 0.0f, 1.0f},
            TerrainHill{nan, 0.0f, 1.0f, 1.0f},
            TerrainFlat{0.0f, 0.0f, 1.0f, -1.0f, 0.0f},
            TerrainFlat{0.0f, 0.0f, 1.0f, 1.0f, infinity},
            onePoint,
        };

        for (size_t i = 0; i < faulty.size(); ++i) {
            const Vector<TerrainShape> shapes{TerrainLevel{1.0f}, faulty[i]};
            const std::expected<ShapedTerrain, String> shaped = ShapeTerrain({ground.data(), ground.size()}, kSize, kMin, kMax, {shapes.data(), shapes.size()});
            ASSERT_FALSE(shaped.has_value()) << i;
            EXPECT_NE(shaped.error().find("operation 1"), String::npos) << shaped.error().c_str();
        }
        EXPECT_FALSE(ShapeTerrain({ground.data(), ground.size()}, kSize, 1.0f, 1.0f, {}).has_value());
        EXPECT_FALSE(ShapeTerrain({ground.data(), ground.size()}, kSize, nan, 1.0f, {}).has_value());
        EXPECT_FALSE(ShapeTerrain({ground.data(), ground.size()}, {0.0f, 16.0f}, kMin, kMax, {}).has_value());
        EXPECT_FALSE(ShapeTerrain({ground.data(), ground.size()}, {16.0f, infinity}, kMin, kMax, {}).has_value());
        EXPECT_FALSE(ShapeTerrain({ground.data(), ground.size() - 2}, kSize, kMin, kMax, {}).has_value());
    }

}  // namespace BECore::Tests
