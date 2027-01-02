#include <Stress/RideField.h>
#include <gtest/gtest.h>

namespace BECore::Stress::Tests {

    namespace {

        /// Whether one of the first @p count tiles is under @p place
        bool IsOnATile(uint32_t count, const Vec3d& place) {
            for (uint32_t i = 0; i < count; ++i) {
                const Vec3d middle = PlaceRideTile(i);
                if (std::abs(place.x - middle.x) <= 0.5 * kRideTileSize && std::abs(place.z - middle.z) <= 0.5 * kRideTileSize) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    TEST(RideFieldTest, TheTilesOfASquareNumberFillOneSquareWithoutOverlap) {
        constexpr uint32_t kSide = 8;
        Vector<uint32_t> tiles(size_t{kSide} * kSide, 0u);
        for (uint32_t i = 0; i < kSide * kSide; ++i) {
            const Vec3d middle = PlaceRideTile(i);
            const double column = middle.x / kRideTileSize + 0.5 * kSide - 0.5;
            const double row = middle.z / kRideTileSize + 0.5 * kSide - 0.5;
            ASSERT_TRUE(column >= 0.0 && column < kSide && row >= 0.0 && row < kSide) << i;
            ++tiles[static_cast<size_t>(row) * kSide + static_cast<size_t>(column)];
        }
        EXPECT_EQ(tiles, Vector<uint32_t>(size_t{kSide} * kSide, 1u));
    }

    TEST(RideFieldTest, TheWholePathIsOverTiles) {
        for (const uint32_t count : {1u, 2u, 4u, 9u, 16u, 20u, 1024u}) {
            const Vec3d start = RideAt(count, 0).place;
            uint64_t frame = 0;
            double gone = 0.0;
            do {
                ASSERT_TRUE(IsOnATile(count, RideAt(count, frame).place)) << count << " tiles, frame " << frame;
                ++frame;
                gone = (RideAt(count, frame).place - start).Length();
            } while (gone > kRideMetresPerFrame || frame < 10);
        }
    }

    TEST(RideFieldTest, TheCameraGoesTheSameWayEveryFrameAndLooksAlongIt) {
        constexpr uint32_t kCount = 1024;
        for (uint64_t frame = 0; frame < 5000; frame += 97) {
            const RidePose pose = RideAt(kCount, frame);
            const Vec3d step = RideAt(kCount, frame + 1).place - pose.place;
            EXPECT_NEAR(step.Length(), kRideMetresPerFrame, 1e-3) << frame;
            // A camera looks along the -Z of its node
            EXPECT_NEAR(-std::sin(pose.yaw), step.x / step.Length(), 1e-2) << frame;
            EXPECT_NEAR(-std::cos(pose.yaw), step.z / step.Length(), 1e-2) << frame;
        }
    }

}  // namespace BECore::Stress::Tests
