#include <BECore/Terrain/TerrainPainting.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 9;
        constexpr uint32_t kPixels = 16;  // over 16 x 16 metres: the middle of pixel 0 is at -7.5 m

        /// A tile of 16 x 16 metres whose height is @p rise times x
        HeightField Plane(float rise) {
            Vector<float> samples;
            for (uint32_t row = 0; row < kSide; ++row) {
                for (uint32_t column = 0; column < kSide; ++column) {
                    samples.push_back(rise * (static_cast<float>(column) * 2.0f - 8.0f));
                }
            }
            return Require(HeightField::FromSamples(std::move(samples), kSide, {16.0f, 16.0f}));
        }

        PaintedTerrain Paint(const HeightField& field, const Vector<TerrainPaintRule>& rules) {
            const std::expected<PaintedTerrain, String> painted = PaintTerrain(field, kPixels, {rules.data(), rules.size()});
            EXPECT_TRUE(painted.has_value()) << (painted ? "" : painted.error().c_str());
            return painted.value_or(PaintedTerrain{{}, {}});
        }

        /// Red, green and blue of a pixel: the weights of layers 1 to 3
        Array<int, 3> Weights(const PaintedTerrain& map, uint32_t column, uint32_t row) {
            const size_t at = (size_t{row} * kPixels + column) * 4;
            return {map.pixels[at], map.pixels[at + 1], map.pixels[at + 2]};
        }

        constexpr Array<int, 3> kNone{0, 0, 0};
        constexpr Array<int, 3> kFirst{255, 0, 0};
        constexpr Array<int, 3> kSecond{0, 255, 0};

    }  // namespace

    TEST(TerrainPaintingTest, ATileWithoutRulesIsAllLayerZero) {
        const PaintedTerrain map = Paint(Plane(0.0f), {});

        ASSERT_EQ(map.pixels.size(), size_t{kPixels} * kPixels * 4);
        EXPECT_EQ(Weights(map, 3, 7), kNone);
        EXPECT_EQ(map.pixels[3], 255) << "opaque";
        EXPECT_FLOAT_EQ(map.shares[0], 1.0f);
        EXPECT_FLOAT_EQ(map.shares[1], 0.0f);
    }

    TEST(TerrainPaintingTest, ALaterRulePaintsOverTheEarlierOnes) {
        const TerrainPaintRule all{2, TerrainFill{}};
        const TerrainPaintRule middle{1, TerrainCircle{0.0f, 0.0f, 3.0f, 0.0f}};

        const PaintedTerrain over = Paint(Plane(0.0f), {all, middle});
        EXPECT_EQ(Weights(over, 8, 8), kFirst);
        EXPECT_EQ(Weights(over, 0, 0), kSecond);

        const PaintedTerrain under = Paint(Plane(0.0f), {middle, all});
        EXPECT_EQ(Weights(under, 8, 8), kSecond);
        EXPECT_FLOAT_EQ(under.shares[2], 1.0f);
    }

    TEST(TerrainPaintingTest, TheTopRowIsTheMinusZEdgeAndEachRowRunsFromMinusX) {
        const PaintedTerrain map = Paint(Plane(0.0f), {{1, TerrainCircle{-7.5f, -7.5f, 0.1f, 0.0f}}, {2, TerrainCircle{7.5f, -7.5f, 0.1f, 0.0f}}});

        EXPECT_EQ(Weights(map, 0, 0), kFirst);
        EXPECT_EQ(Weights(map, kPixels - 1, 0), kSecond);
        EXPECT_EQ(Weights(map, 0, kPixels - 1), kNone);
    }

    TEST(TerrainPaintingTest, ThePartsOfAPixelNeverAddUpToMoreThanTheWhole) {
        // Each blends over the whole tile, so every mix of the layers appears
        const PaintedTerrain map = Paint(Plane(0.0f), {{1, TerrainCircle{-8.0f, 0.0f, 0.1f, 20.0f}}, {2, TerrainCircle{8.0f, 0.0f, 0.1f, 20.0f}}, {3, TerrainCircle{0.0f, 8.0f, 0.1f, 20.0f}}});

        for (uint32_t row = 0; row < kPixels; ++row) {
            for (uint32_t column = 0; column < kPixels; ++column) {
                const Array<int, 3> weights = Weights(map, column, row);
                EXPECT_LE(weights[0] + weights[1] + weights[2], 255) << column << " " << row;
            }
        }
        EXPECT_NEAR(map.shares[0] + map.shares[1] + map.shares[2] + map.shares[3], 1.0f, 1e-4f);
        EXPECT_GT(map.shares[3], 0.0f);
    }

    TEST(TerrainPaintingTest, SlopeRampsBetweenItsAngles) {
        const HeightField steep = Plane(1.0f);  // 45 degrees

        EXPECT_EQ(Weights(Paint(steep, {{1, TerrainSlopeBand{30.0f, 40.0f}}}), 8, 8), kFirst);
        EXPECT_EQ(Weights(Paint(steep, {{1, TerrainSlopeBand{50.0f, 60.0f}}}), 8, 8), kNone);
        EXPECT_EQ(Weights(Paint(steep, {{1, TerrainSlopeBand{60.0f, 50.0f}}}), 8, 8), kFirst) << "turned round";
        EXPECT_NEAR(Weights(Paint(steep, {{1, TerrainSlopeBand{40.0f, 50.0f}}}), 8, 8)[0], 128, 1);
        EXPECT_EQ(Weights(Paint(Plane(0.0f), {{1, TerrainSlopeBand{30.0f, 40.0f}}}), 8, 8), kNone);
    }

    TEST(TerrainPaintingTest, HeightRampsBetweenItsHeights) {
        const HeightField rising = Plane(1.0f);  // the height is x

        const PaintedTerrain high = Paint(rising, {{1, TerrainHeightBand{-2.0f, 2.0f}}});
        EXPECT_EQ(Weights(high, 0, 8), kNone);
        EXPECT_EQ(Weights(high, kPixels - 1, 8), kFirst);
        EXPECT_GT(Weights(high, 8, 8)[0], 0);
        EXPECT_LT(Weights(high, 8, 8)[0], 255);

        const PaintedTerrain low = Paint(rising, {{1, TerrainHeightBand{2.0f, -2.0f}}});
        EXPECT_EQ(Weights(low, 0, 8), kFirst);
        EXPECT_EQ(Weights(low, kPixels - 1, 8), kNone);
    }

    TEST(TerrainPaintingTest, ARoadIsPaintedAlongItsLine) {
        // Along x at z = 0.5, the middle of row 8, whatever its height
        const PaintedTerrain map = Paint(Plane(0.0f), {{1, TerrainRoadBand{{{-8.0f, 50.0f, 0.5f}, {8.0f, 50.0f, 0.5f}}, 4.0f, 2.0f}}});

        EXPECT_EQ(Weights(map, 0, 8), kFirst);
        EXPECT_EQ(Weights(map, kPixels - 1, 10), kFirst) << "half the width away";
        EXPECT_NEAR(Weights(map, 5, 11)[0], 128, 1) << "half way over the blend";
        EXPECT_EQ(Weights(map, 5, 12), kNone);
        EXPECT_EQ(Weights(map, 5, 3), kNone);
    }

    TEST(TerrainPaintingTest, RefusesWhatIsNoMapAndNoRule) {
        const HeightField field = Plane(0.0f);
        const float nan = std::numeric_limits<float>::quiet_NaN();

        EXPECT_FALSE(PaintTerrain(field, 100, {}).has_value());
        EXPECT_FALSE(PaintTerrain(field, 2, {}).has_value());
        EXPECT_FALSE(PaintTerrain(field, kMaxWeightMapSide * 2, {}).has_value());
        EXPECT_FALSE(PaintTerrain(HeightField{}, kPixels, {}).has_value());

        const Vector<TerrainPaintRule> faulty{
            {kTerrainLayers, TerrainFill{}},
            {1, TerrainSlopeBand{10.0f, 100.0f}},
            {1, TerrainSlopeBand{10.0f, 10.0f}},
            {1, TerrainHeightBand{nan, 1.0f}},
            {1, TerrainCircle{0.0f, 0.0f, 0.0f, 1.0f}},
            {1, TerrainCircle{0.0f, 0.0f, 1.0f, -1.0f}},
            {1, TerrainRoadBand{{{0.0f, 0.0f, 0.0f}}, 4.0f, 1.0f}},
        };
        for (size_t i = 0; i < faulty.size(); ++i) {
            const Vector<TerrainPaintRule> rules{{1, TerrainFill{}}, faulty[i]};
            const std::expected<PaintedTerrain, String> painted = PaintTerrain(field, kPixels, {rules.data(), rules.size()});
            ASSERT_FALSE(painted.has_value()) << i;
            EXPECT_NE(painted.error().find("rule 1"), String::npos) << painted.error().c_str();
        }
    }

}  // namespace BECore::Tests
