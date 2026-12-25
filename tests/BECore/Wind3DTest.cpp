#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/Wind3D.h>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kBend = 0.25f;
        constexpr float kHeight = 2.0f;
        constexpr float kNear = 1.0e-4f;

        /// A wind without gusts whose plants of phase 0 stand at their own strength at time 0
        Wind3D Steady(float yawRadians = 0.0f) {
            return Wind3D{.yawRadians = yawRadians, .strength = 1.0f, .gusts = 0.0f};
        }

        Vec2 TopOffset(const Wind3D& wind, const Vec4& root = {}) {
            return WindOffset(MakeWindConstants(wind), root, kBend, root.y + kHeight);
        }

    }  // namespace

    TEST(Wind3DTest, NoStrengthAndAValueThatIsNoNumberAreNoWind) {
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        Vector<Wind3D> still(7, Steady());
        still[0].strength = 0.0f;
        still[1].strength = -1.0f;
        still[2].strength = kNan;
        still[3].yawRadians = kInfinity;
        still[4].gusts = kNan;
        still[5].swayFrequency = kInfinity;
        still[6].time = std::numeric_limits<double>::infinity();

        for (size_t i = 0; i < still.size(); ++i) {
            SCOPED_TRACE(i);
            const WindConstants constants = MakeWindConstants(still[i]);
            EXPECT_EQ(MaxWindFactor(constants), 0.0f);
            const Vec2 offset = TopOffset(still[i]);
            EXPECT_EQ(offset.x, 0.0f);
            EXPECT_EQ(offset.y, 0.0f);
        }
    }

    TEST(Wind3DTest, APointMovesDownwindByTheSquareOfItsHeightAboveTheRootWhichStays) {
        // 0 blows toward +X, a quarter of a turn toward -Z
        const Vec2 along = TopOffset(Steady());
        EXPECT_NEAR(along.x, kBend * kHeight * kHeight, kNear);
        EXPECT_NEAR(along.y, 0.0f, kNear);
        const Vec2 turned = TopOffset(Steady(std::numbers::pi_v<float> / 2.0f));
        EXPECT_NEAR(turned.x, 0.0f, kNear);
        EXPECT_NEAR(turned.y, -kBend * kHeight * kHeight, kNear);

        const WindConstants constants = MakeWindConstants(Steady());
        const Vec4 root{3.0f, 1.0f, -2.0f, 0.0f};
        EXPECT_EQ(WindOffset(constants, root, kBend, root.y).x, 0.0f);
        EXPECT_EQ(WindOffset(constants, root, kBend, root.y - 1.0f).x, 0.0f);
        EXPECT_NEAR(WindOffset(constants, root, kBend, root.y + 0.5f * kHeight).x, 0.25f * along.x, kNear);
    }

    TEST(Wind3DTest, APlantsPhaseAndItsPlaceInTheGustsChangeHowFarItLeans) {
        EXPECT_GT(TopOffset(Steady(), Vec4{0.0f, 0.0f, 0.0f, 0.25f}).x, TopOffset(Steady(), Vec4{0.0f, 0.0f, 0.0f, 0.75f}).x);

        Wind3D gusty = Steady();
        gusty.gusts = 0.5f;
        const float quarter = 0.25f * gusty.gustSize;
        EXPECT_GT(TopOffset(gusty, Vec4{quarter, 0.0f, 0.0f, 0.0f}).x, TopOffset(gusty, Vec4{-quarter, 0.0f, 0.0f, 0.0f}).x);
        // Across the wind the gust is the same
        EXPECT_NEAR(TopOffset(gusty, Vec4{0.0f, 0.0f, quarter, 0.0f}).x, TopOffset(gusty).x, kNear);

        gusty.gustSize = 0.0f;
        EXPECT_NEAR(TopOffset(gusty, Vec4{quarter, 0.0f, 0.0f, 0.0f}).x, TopOffset(Steady()).x, kNear);
    }

    TEST(Wind3DTest, ALongRunMovesAsANewOne) {
        Wind3D wind{.yawRadians = 0.5f, .strength = 1.0f, .gustSize = 16.0f, .gustSpeed = 4.0f, .swayFrequency = 0.5f, .time = 0.25};
        const Vec4 root{2.0f, 0.0f, 5.0f, 0.1f};
        const Vec2 early = TopOffset(wind, root);
        // Whole periods of the gusts and of the sway later, far past where a float of seconds loses the fraction
        wind.time += 4.0 * 10'000'000;
        const Vec2 late = TopOffset(wind, root);
        EXPECT_NEAR(late.x, early.x, kNear);
        EXPECT_NEAR(late.y, early.y, kNear);
    }

    TEST(Wind3DTest, TheLargestFactorBoundsEveryOffset) {
        Wind3D wind{.yawRadians = 0.7f, .strength = 3.0f, .gusts = 4.0f, .gustSize = 3.0f, .swayFrequency = 1.3f};
        const float reach = MaxWindFactor(MakeWindConstants(wind)) * kBend * kHeight * kHeight;
        float farthest = 0.0f;
        for (int step = 0; step < 400; ++step) {
            wind.time = 0.037 * step;
            const Vec4 root{0.31f * static_cast<float>(step), 0.0f, -0.17f * static_cast<float>(step), 0.013f * static_cast<float>(step)};
            const Vec2 offset = TopOffset(wind, root);
            farthest = std::max(farthest, std::hypot(offset.x, offset.y));
        }
        EXPECT_LE(farthest, reach + kNear);
        // And it is not far above what the gusts and the sway reach together
        EXPECT_GT(farthest, 0.8f * reach);
    }

    TEST(Wind3DTest, AnInstanceThatBendsKeepsItsRootInPlaceOfTheLocalLights) {
        InstanceData data;
        data.params.w = 3.0f;
        data.lights = Vec4{1.0f, 2.0f, 3.0f, 4.0f};
        const InstanceData before = data;
        for (const float rigid : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
            InstanceBatches::Bend(data, rigid, Vec3{5.0f, 6.0f, 7.0f}, 0.5f);
        }
        EXPECT_EQ(std::memcmp(&data, &before, sizeof(data)), 0);

        InstanceBatches::Bend(data, kBend, Vec3{5.0f, 6.0f, 7.0f}, 0.5f);
        EXPECT_EQ(data.pbr.w, kBend);
        EXPECT_EQ(data.lights.x, 5.0f);
        EXPECT_EQ(data.lights.y, 6.0f);
        EXPECT_EQ(data.lights.z, 7.0f);
        EXPECT_EQ(data.lights.w, 0.5f);
        EXPECT_EQ(data.params.w, 0.0f);
    }

}  // namespace BECore::Tests
