#include <Stress/CrowdField.h>
#include <gtest/gtest.h>

namespace BECore::Stress::Tests {

    TEST(CrowdFieldTest, TheCharactersStandApartInsideTheField) {
        for (const uint32_t count : {1u, 7u, 50u, 1000u}) {
            Vector<CrowdPlacement> placed;
            for (uint32_t i = 0; i < count; ++i) {
                placed.push_back(PlaceCharacter(i, count));
            }
            for (uint32_t i = 0; i < count; ++i) {
                const CrowdPlacement& one = placed[i];
                const float reach = one.scale * kCrowdFigureReach;
                EXPECT_LE(std::abs(one.position.x) + reach, 0.5f * kCrowdFieldSide + 1e-3f) << count << " " << i;
                EXPECT_LE(std::abs(one.position.z) + reach, 0.5f * kCrowdFieldSide + 1e-3f) << count << " " << i;
                for (uint32_t other = 0; other < i; ++other) {
                    const Vec3 apart = one.position - placed[other].position;
                    EXPECT_GE(std::max(std::abs(apart.x), std::abs(apart.z)), 2.0f * reach - 1e-3f) << count << " " << i << " " << other;
                }
            }
        }
    }

    TEST(CrowdFieldTest, ACharacterKeepsWhatItPlaysWhenTheCountChanges) {
        bool walks = false;
        bool idles = false;
        bool waves = false;
        for (uint32_t i = 0; i < 32; ++i) {
            const CrowdPlacement few = PlaceCharacter(i, 32);
            const CrowdPlacement many = PlaceCharacter(i, 4000);
            EXPECT_EQ(many.walks, few.walks) << i;
            EXPECT_EQ(many.waves, few.waves) << i;
            EXPECT_EQ(many.startTime, few.startTime) << i;
            EXPECT_EQ(many.speed, few.speed) << i;
            EXPECT_EQ(many.heading, few.heading) << i;
            walks = walks || few.walks;
            idles = idles || !few.walks;
            waves = waves || few.waves;
        }
        EXPECT_TRUE(walks && idles && waves) << "a crowd shows every kind";
    }

}  // namespace BECore::Stress::Tests
