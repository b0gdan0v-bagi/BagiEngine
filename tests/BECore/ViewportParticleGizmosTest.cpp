// What the Viewport outlines for a selected emitter: the pure part, which is the geometry the drawing only strokes.

#include <Widgets/Viewport/ViewportParticleGizmos.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-3f;
        constexpr float kHalfSqrt2 = 0.70710678f;
        constexpr float kFinitePlenty = 1e12f;  // far above what the limits of `ParticleLimits` allow, far below what a float loses

        const Rect kArea{10.0f, 20.0f, 40.0f, 30.0f};
        const Vec2 kAreaCenter{30.0f, 35.0f};

        ParticleEffect Effect(ParticleShape shape) {
            ParticleEffect effect;
            effect.shape = shape;
            return effect;
        }

        void ExpectNear(const Vec2& actual, const Vec2& expected) {
            EXPECT_NEAR(actual.x, expected.x, kTolerance);
            EXPECT_NEAR(actual.y, expected.y, kTolerance);
        }

        void ExpectNear(const Rect& actual, const Rect& expected) {
            EXPECT_NEAR(actual.x, expected.x, kTolerance);
            EXPECT_NEAR(actual.y, expected.y, kTolerance);
            EXPECT_NEAR(actual.w, expected.w, kTolerance);
            EXPECT_NEAR(actual.h, expected.h, kTolerance);
        }

        bool IsFinite(const Vec2& point) {
            return std::isfinite(point.x) && std::isfinite(point.y);
        }

        bool IsFinite(const Rect& rect) {
            return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.w) && std::isfinite(rect.h);
        }

        bool IsBounded(const Rect& rect) {
            return IsFinite(rect) && std::abs(rect.x) < kFinitePlenty && std::abs(rect.y) < kFinitePlenty && rect.w < kFinitePlenty && rect.h < kFinitePlenty;
        }

        Vec2 OnCone(float degrees) {
            const float radians = degrees * std::numbers::pi_v<float> / 180.0f;
            return {kAreaCenter.x + kEmitterConeLength * std::cos(radians), kAreaCenter.y + kEmitterConeLength * std::sin(radians)};
        }

    }  // namespace

    TEST(ViewportParticleGizmosTest, ARectEmitterOutlinesItsAreaAndHasNoRadius) {
        const EmitterOutline outline = BuildEmitterOutline(Effect(ParticleShape::Rect), kArea);
        EXPECT_EQ(outline.shape, ParticleShape::Rect);
        ExpectNear(outline.area, kArea);
        ExpectNear(outline.center, kAreaCenter);
        EXPECT_EQ(outline.radius, 0.0f);
    }

    TEST(ViewportParticleGizmosTest, ACircleEmitterHasItsRadiusAtTheCenterOfTheArea) {
        ParticleEffect effect = Effect(ParticleShape::Circle);
        effect.shapeRadius = 25.0f;
        const EmitterOutline outline = BuildEmitterOutline(effect, kArea);
        EXPECT_EQ(outline.shape, ParticleShape::Circle);
        EXPECT_EQ(outline.radius, 25.0f);
        ExpectNear(outline.center, kAreaCenter);
    }

    TEST(ViewportParticleGizmosTest, APointEmitterIsACrossAtTheCenterEvenWithARadiusSet) {
        ParticleEffect effect = Effect(ParticleShape::Point);
        effect.shapeRadius = 25.0f;
        const EmitterOutline outline = BuildEmitterOutline(effect, kArea);
        EXPECT_EQ(outline.shape, ParticleShape::Point);
        EXPECT_EQ(outline.radius, 0.0f);
        ExpectNear(outline.center, kAreaCenter);
    }

    TEST(ViewportParticleGizmosTest, TheConeHasNoEdgesForTheFullCircle) {
        ParticleEffect effect;
        effect.spread = 360.0f;
        EXPECT_FALSE(BuildEmitterOutline(effect, kArea).hasCone);
    }

    TEST(ViewportParticleGizmosTest, ANarrowConeIsHalfTheSpreadEitherSideOfTheDirection) {
        ParticleEffect effect;
        effect.direction = 0.0f;
        effect.spread = 90.0f;
        const EmitterOutline outline = BuildEmitterOutline(effect, kArea);
        ASSERT_TRUE(outline.hasCone);
        ExpectNear(outline.coneEnds[0], {kAreaCenter.x + kEmitterConeLength * kHalfSqrt2, kAreaCenter.y - kEmitterConeLength * kHalfSqrt2});
        ExpectNear(outline.coneEnds[1], {kAreaCenter.x + kEmitterConeLength * kHalfSqrt2, kAreaCenter.y + kEmitterConeLength * kHalfSqrt2});
    }

    TEST(ViewportParticleGizmosTest, ASpreadOfZeroPutsBothEdgesOnTheDirectionAndZeroDegreesPointsRight) {
        ParticleEffect effect;
        effect.direction = 0.0f;
        effect.spread = 0.0f;
        const EmitterOutline outline = BuildEmitterOutline(effect, kArea);
        ASSERT_TRUE(outline.hasCone);
        ExpectNear(outline.coneEnds[0], {kAreaCenter.x + kEmitterConeLength, kAreaCenter.y});
        ExpectNear(outline.coneEnds[1], outline.coneEnds[0]);
    }

    TEST(ViewportParticleGizmosTest, ANegativeDirectionTurnsTheConeCounterClockwiseAndNinetyIsDown) {
        ParticleEffect effect;
        effect.direction = -90.0f;
        effect.spread = 90.0f;
        const EmitterOutline up = BuildEmitterOutline(effect, kArea);
        ExpectNear(up.coneEnds[0], OnCone(-135.0f));
        ExpectNear(up.coneEnds[1], OnCone(-45.0f));
        EXPECT_LT(up.coneEnds[0].y, kAreaCenter.y);

        effect.direction = 90.0f;
        effect.spread = 0.0f;
        EXPECT_GT(BuildEmitterOutline(effect, kArea).coneEnds[0].y, kAreaCenter.y);
    }

    TEST(ViewportParticleGizmosTest, TheExtentGrowsTheAreaByTheFarthestAParticleTravelsAndItsSize) {
        ParticleEffect effect = Effect(ParticleShape::Rect);
        effect.speedMax = 100.0f;
        effect.lifetimeMax = 2.0f;
        effect.gravityX = -20.0f;
        effect.gravityY = 10.0f;
        effect.size = ParticleCurve(8.0f, 4.0f);
        effect.sizeJitter = 0.5f;
        // 100 * 2 + 0.5 * 20 * 2 * 2 + 8 * 1.5
        constexpr float kReach = 252.0f;
        ExpectNear(BuildEmitterOutline(effect, kArea).extent, {kArea.x - kReach, kArea.y - kReach, kArea.w + 2.0f * kReach, kArea.h + 2.0f * kReach});
    }

    TEST(ViewportParticleGizmosTest, TheExtentOfACircleAndOfAPointStartsFromWhatTheyBeBornIn) {
        ParticleEffect effect = Effect(ParticleShape::Circle);
        effect.shapeRadius = 10.0f;
        effect.speedMax = 50.0f;
        effect.lifetimeMax = 1.0f;
        effect.size = ParticleCurve(6.0f, 0.0f);
        // 50 * 1 + 6
        constexpr float kReach = 56.0f;
        ExpectNear(BuildEmitterOutline(effect, kArea).extent, {kAreaCenter.x - 10.0f - kReach, kAreaCenter.y - 10.0f - kReach, 2.0f * (10.0f + kReach), 2.0f * (10.0f + kReach)});

        effect.shape = ParticleShape::Point;
        ExpectNear(BuildEmitterOutline(effect, kArea).extent, {kAreaCenter.x - kReach, kAreaCenter.y - kReach, 2.0f * kReach, 2.0f * kReach});
    }

    TEST(ViewportParticleGizmosTest, ADefaultEffectHasTheShapesOfItsDefaults) {
        const EmitterOutline outline = BuildEmitterOutline(ParticleEffect(), kArea);
        EXPECT_EQ(outline.shape, ParticleShape::Point);
        EXPECT_FALSE(outline.hasCone);
        // 120 * 0.8 + 8
        constexpr float kReach = 104.0f;
        ExpectNear(outline.extent, {kAreaCenter.x - kReach, kAreaCenter.y - kReach, 2.0f * kReach, 2.0f * kReach});
    }

    TEST(ViewportParticleGizmosTest, HostileValuesGiveFiniteShapes) {
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInf = std::numeric_limits<float>::infinity();
        ParticleEffect nan;
        nan.shape = ParticleShape::Circle;
        nan.shapeRadius = kNan;
        nan.speedMin = kNan;
        nan.speedMax = kNan;
        nan.lifetimeMax = kNan;
        nan.gravityX = kNan;
        nan.direction = kNan;
        nan.spread = kNan;
        nan.size = ParticleCurve(kNan, kInf);
        nan.sizeJitter = kNan;

        ParticleEffect huge;
        huge.shape = ParticleShape::Circle;
        huge.shapeRadius = std::numeric_limits<float>::max();
        huge.speedMax = std::numeric_limits<float>::max();
        huge.lifetimeMax = std::numeric_limits<float>::max();
        huge.gravityY = -std::numeric_limits<float>::max();
        huge.direction = std::numeric_limits<float>::max();
        huge.size = ParticleCurve(std::numeric_limits<float>::max(), kInf);
        huge.sizeJitter = kInf;

        ParticleEffect swapped;
        swapped.speedMin = 500.0f;
        swapped.speedMax = 10.0f;
        swapped.lifetimeMin = 9.0f;
        swapped.lifetimeMax = 1.0f;

        for (const ParticleEffect* effect : {&nan, &huge, &swapped}) {
            const EmitterOutline outline = BuildEmitterOutline(*effect, kArea);
            EXPECT_TRUE(IsBounded(outline.extent));
            EXPECT_TRUE(IsFinite(outline.center));
            EXPECT_TRUE(std::isfinite(outline.radius));
            if (outline.hasCone) {
                EXPECT_TRUE(IsFinite(outline.coneEnds[0]));
                EXPECT_TRUE(IsFinite(outline.coneEnds[1]));
            }
        }
        // A min above its max swaps, so the larger of the two is the speed
        EXPECT_GT(BuildEmitterOutline(swapped, kArea).extent.w, kArea.w + 2.0f * 500.0f * 1.0f);
    }

}  // namespace BECore::Tests
