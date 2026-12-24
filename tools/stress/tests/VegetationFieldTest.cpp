#include <Stress/VegetationField.h>
#include <gtest/gtest.h>

namespace BECore::Stress::Tests {

    namespace {

        constexpr uint32_t kMany = 100000;

        bool IsSame(const VegetationPlacement& left, const VegetationPlacement& right) {
            return left.kind == right.kind && left.position.x == right.position.x && left.position.y == right.position.y && left.position.z == right.position.z && left.turn == right.turn &&
                   left.scale == right.scale;
        }

    }  // namespace

    /// A plant asked again, after any other, is the same: a bigger count keeps the first plants
    TEST(VegetationFieldTest, APlantComesFromItsIndexAlone) {
        constexpr uint32_t kChecked = 100;
        Vector<VegetationPlacement> first;
        for (uint32_t i = 0; i < kChecked; ++i) {
            first.push_back(PlaceVegetation(i));
        }
        for (uint32_t i = kChecked; i-- > 0;) {
            EXPECT_TRUE(IsSame(PlaceVegetation(i), first[i])) << i;
        }
        EXPECT_FALSE(IsSame(first[0], first[1]));
    }

    TEST(VegetationFieldTest, EveryPlantStandsOnTheGroundInsideTheField) {
        constexpr float kHalf = 0.5f * kVegetationFieldSide;
        for (uint32_t i = 0; i < kMany; ++i) {
            const VegetationPlacement plant = PlaceVegetation(i);
            ASSERT_LE(std::abs(plant.position.x), kHalf) << i;
            ASSERT_LE(std::abs(plant.position.z), kHalf) << i;
            ASSERT_EQ(plant.position.y, 0.0f) << i;
            ASSERT_GT(plant.scale, 0.0f) << i;
        }
    }

    TEST(VegetationFieldTest, TheFieldIsMostlyGrassWithSomeFlowersAndAFewTrees) {
        uint32_t flowers = 0;
        uint32_t trees = 0;
        for (uint32_t i = 0; i < kMany; ++i) {
            const VegetationKind kind = PlaceVegetation(i).kind;
            flowers += kind == VegetationKind::Flower ? 1 : 0;
            trees += kind == VegetationKind::Tree ? 1 : 0;
        }
        const uint32_t grass = kMany - flowers - trees;
        EXPECT_GT(grass, kMany * 4 / 5);
        EXPECT_GT(flowers, kMany / 20);
        EXPECT_GT(trees, 0u);
        EXPECT_LT(trees, kMany / 100);
    }

}  // namespace BECore::Stress::Tests
