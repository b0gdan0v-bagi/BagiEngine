#include <Stress/CubeField.h>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Stress::Tests {

    namespace {

        /// What a turn about the upright axis sweeps: half the diagonal of the cube's top face
        float ReachOf(const CubePlacement& cube) {
            return 0.5f * cube.side * std::numbers::sqrt2_v<float>;
        }

    }  // namespace

    TEST(CubeFieldTest, EveryCubeStandsInsideTheFieldAboveTheFloor) {
        constexpr float kHalfField = 0.5f * kCubeFieldSide;
        for (const uint32_t count : {1u, 2u, 5u, 100u, 5000u}) {
            for (uint32_t i = 0; i < count; ++i) {
                const CubePlacement cube = PlaceCube(i, count);
                ASSERT_GT(cube.side, 0.0f);
                ASSERT_LE(cube.side, kCubeMaxSide);
                ASSERT_LE(std::abs(cube.position.x) + ReachOf(cube), kHalfField) << i << " of " << count;
                ASSERT_LE(std::abs(cube.position.z) + ReachOf(cube), kHalfField) << i << " of " << count;
                ASSERT_GT(cube.position.y - 0.5f * cube.side, 0.0f) << i << " of " << count;
                ASSERT_GE(std::abs(cube.rate), kCubeMinRate);
                ASSERT_LE(std::abs(cube.rate), kCubeMaxRate);
                ASSERT_EQ(cube.tint.a, 255);
            }
        }
    }

    TEST(CubeFieldTest, AWorldOfViewsWidensTheFieldAndTheCellsWithIt) {
        constexpr uint32_t kCount = 400;
        constexpr uint32_t kWorld = 4;
        constexpr float kHalfField = 0.5f * kCubeFieldSide * kWorld;
        float furthest = 0.0f;
        for (uint32_t i = 0; i < kCount; ++i) {
            const CubePlacement cube = PlaceCube(i, kCount, kWorld);
            const CubePlacement ofOneView = PlaceCube(i, kCount);
            EXPECT_FLOAT_EQ(cube.position.x, ofOneView.position.x * kWorld) << i;
            EXPECT_FLOAT_EQ(cube.position.z, ofOneView.position.z * kWorld) << i;
            ASSERT_LE(cube.side, kCubeMaxSide) << i;
            ASSERT_LE(std::abs(cube.position.x) + ReachOf(cube), kHalfField) << i;
            furthest = std::max(furthest, std::abs(cube.position.x));
        }
        EXPECT_GT(furthest, 0.5f * kCubeFieldSide) << "past the field of one view";
    }

    TEST(CubeFieldTest, NoTwoCubesTouchHoweverTheyAreTurned) {
        constexpr uint32_t kCount = 150;  // a grid whose last row is not full
        for (uint32_t i = 0; i < kCount; ++i) {
            const CubePlacement first = PlaceCube(i, kCount);
            for (uint32_t j = i + 1; j < kCount; ++j) {
                const CubePlacement second = PlaceCube(j, kCount);
                const float distance = std::hypot(first.position.x - second.position.x, first.position.z - second.position.z);
                ASSERT_GT(distance, ReachOf(first) + ReachOf(second)) << i << " and " << j;
            }
        }
    }

    TEST(CubeFieldTest, TheSameCubeIsTheSameEveryTimeAndKeepsItsLookWhenTheCountGrows) {
        const CubePlacement once = PlaceCube(7, 100);
        const CubePlacement again = PlaceCube(7, 100);
        const CubePlacement ofMore = PlaceCube(7, 400);

        EXPECT_EQ(once.position, again.position);
        EXPECT_EQ(once.side, again.side);
        for (const CubePlacement& cube : {again, ofMore}) {
            EXPECT_TRUE(cube.tint.r == once.tint.r && cube.tint.g == once.tint.g && cube.tint.b == once.tint.b);
            EXPECT_EQ(cube.phase, once.phase);
            EXPECT_EQ(cube.rate, once.rate);
        }
        EXPECT_NE(PlaceCube(8, 100).phase, once.phase);
    }

}  // namespace BECore::Stress::Tests
