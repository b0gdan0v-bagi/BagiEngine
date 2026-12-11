#include <Stress/BallField.h>
#include <Stress/BallField3D.h>
#include <Stress/StressSettings.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Stress::Tests {

    namespace {

        constexpr uint32_t kCounts[] = {0, 1, 2, 63, 64, 65, 129, 700, 2000, 10000, 100000, kMaxCount};
        constexpr StressPhysicsMode kShaken = StressPhysicsMode::Shaken;
        constexpr StressPhysicsMode kSettled = StressPhysicsMode::Settled;

        float Distance(const Vec3& a, const Vec3& b) {
            const Vec3 d = a - b;
            return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        }

        /// The whole reach of object @p index is inside the box, and under the height the layers are allowed
        void ExpectInside(const BallField3D& field, uint32_t index, StressPhysicsMode mode) {
            const Vec3 place = field.PlaceOf(index, mode);
            const float radius = field.GetRadius();
            EXPECT_GE(place.x - radius, -kBoxHalfExtent3D) << index;
            EXPECT_LE(place.x + radius, kBoxHalfExtent3D) << index;
            EXPECT_GE(place.z - radius, -kBoxHalfExtent3D) << index;
            EXPECT_LE(place.z + radius, kBoxHalfExtent3D) << index;
            EXPECT_GE(place.y - radius, 0.0f) << index;
            EXPECT_LE(place.y + radius, kFillHeight3D) << index;
        }

    }  // namespace

    TEST(BallField3DTest, MoreObjectsAreSmallerAndTheFewestAreCapped) {
        float previous = kMaxObjectRadius3D;
        for (const uint32_t count : kCounts) {
            const BallField3D field(count);
            EXPECT_LE(field.GetRadius(), previous) << count;
            EXPECT_GT(field.GetRadius(), 0.0f) << count;
            previous = field.GetRadius();
        }
        EXPECT_EQ(BallField3D(1).GetRadius(), kMaxObjectRadius3D);
        EXPECT_LT(BallField3D(2000).GetRadius(), kMaxObjectRadius3D);
    }

    TEST(BallField3DTest, EveryObjectIsLaidInsideTheBoxAtEveryCount) {
        for (const uint32_t count : kCounts) {
            SCOPED_TRACE(count);
            const BallField3D field(count);
            const uint32_t step = count > 20000 ? 997 : 1;
            for (const StressPhysicsMode mode : {kShaken, kSettled}) {
                for (uint32_t i = 0; i < count; i += step) {
                    ExpectInside(field, i, mode);
                }
                if (count > 0) {
                    ExpectInside(field, count - 1, mode);
                }
            }
        }
    }

    TEST(BallField3DTest, NoObjectStartsInsideAnother) {
        for (const uint32_t count : {1u, 7u, 100u, 163u, 700u}) {
            SCOPED_TRACE(count);
            const BallField3D field(count);
            for (const StressPhysicsMode mode : {kShaken, kSettled}) {
                for (uint32_t a = 0; a < count; ++a) {
                    for (uint32_t b = a + 1; b < count; ++b) {
                        ASSERT_GT(Distance(field.PlaceOf(a, mode), field.PlaceOf(b, mode)), 2.0f * field.GetRadius()) << a << " and " << b;
                    }
                }
            }
        }
    }

    TEST(BallField3DTest, SettledLayersStandOnShelvesThatLeaveRoomAboveEveryObject) {
        for (const uint32_t count : kCounts) {
            SCOPED_TRACE(count);
            const BallField3D field(count);
            const float radius = field.GetRadius();
            const uint32_t perLayer = field.GetPlacesPerLayer();
            const uint32_t layers = (count + perLayer - 1) / perLayer;
            EXPECT_EQ(field.GetShelfCount(count), layers > 0 ? layers - 1 : 0);
            // Layer 0 stands on the floor itself and layer L on the shelf of level L
            EXPECT_FLOAT_EQ(field.PlaceOf(0, kSettled).y, radius);
            for (uint32_t level = 1; level <= field.GetShelfCount(count); ++level) {
                const float top = field.GetShelfTop(level);
                const Vec3 onIt = field.PlaceOf(level * perLayer, kSettled);
                EXPECT_FLOAT_EQ(onIt.y - radius, top);
                // The objects of the layer below stay under the shelf, with room that no contact reaches across
                const float below = field.PlaceOf((level - 1) * perLayer, kSettled).y + radius;
                EXPECT_LT(below + 0.25f * radius, top - kShelfThickness3D * radius);
                EXPECT_LE(top, kFillHeight3D);
            }
        }
    }

    TEST(BallField3DTest, TheFirstObjectsStayWhereTheyAreWhileTheyAreCappedAtTheLargestSize) {
        const BallField3D one(1);
        const BallField3D two(2);
        ASSERT_EQ(one.GetRadius(), two.GetRadius());
        for (const StressPhysicsMode mode : {kShaken, kSettled}) {
            EXPECT_EQ(one.PlaceOf(0, mode), two.PlaceOf(0, mode));
        }
        // A bigger count makes smaller objects laid on a finer lattice: the places are not the same then
        EXPECT_NE(BallField3D(2000).PlaceOf(0, kShaken), one.PlaceOf(0, kShaken));
    }

    TEST(BallField3DTest, ShakenLayersAlternateHalfAPlaceToTheSide) {
        const BallField3D field(700);
        const uint32_t perLayer = field.GetPlacesPerLayer();
        ASSERT_GT(perLayer, 0u);
        const Vec3 first = field.PlaceOf(0, kShaken);
        const Vec3 above = field.PlaceOf(perLayer, kShaken);
        EXPECT_NEAR(above.x - first.x, 0.5f * kObjectPitch3D * field.GetRadius(), 1e-4f);
        EXPECT_FLOAT_EQ(above.z, first.z);
        EXPECT_NEAR(above.y - first.y, kObjectPitch3D * field.GetRadius(), 1e-4f);
        EXPECT_FLOAT_EQ(field.PlaceOf(2 * perLayer, kShaken).x, first.x);
    }

    TEST(BallField3DTest, TheShakeIsAClosedPathThatLeavesNoStepLongerThanAnObject) {
        constexpr float kRadius = 0.5f;
        Vec3 previous = ShakeOffset3D(0, kRadius);
        EXPECT_EQ(previous, Vec3());
        for (uint32_t step = 1; step <= kShakePeriodSteps; ++step) {
            const Vec3 offset = ShakeOffset3D(step, kRadius);
            EXPECT_LT(Distance(offset, previous), kRadius) << step;
            EXPECT_EQ(offset, ShakeOffset3D(step + 1000 * kShakePeriodSteps, kRadius)) << step;
            previous = offset;
        }
        EXPECT_NEAR(previous.x, 0.0f, 1e-5f);
        EXPECT_NEAR(previous.y, 0.0f, 1e-5f);
        EXPECT_NEAR(previous.z, 0.0f, 1e-5f);
    }

    TEST(BallField3DTest, OneShapeGivesItselfAndMixedGivesEveryKindButMixed) {
        for (const StressPhysicsShape shape : {StressPhysicsShape::Sphere, StressPhysicsShape::Box, StressPhysicsShape::Capsule, StressPhysicsShape::Hull}) {
            EXPECT_EQ(ShapeOf(0, shape), shape);
            EXPECT_EQ(ShapeOf(12345, shape), shape);
        }
        bool seen[EnumUtils<StressPhysicsShape>::Count()] = {};
        for (uint32_t i = 0; i < 16; ++i) {
            const StressPhysicsShape shape = ShapeOf(i, StressPhysicsShape::Mixed);
            EXPECT_NE(shape, StressPhysicsShape::Mixed);
            seen[static_cast<size_t>(shape)] = true;
        }
        EXPECT_TRUE(seen[static_cast<size_t>(StressPhysicsShape::Sphere)]);
        EXPECT_TRUE(seen[static_cast<size_t>(StressPhysicsShape::Box)]);
        EXPECT_TRUE(seen[static_cast<size_t>(StressPhysicsShape::Capsule)]);
        EXPECT_TRUE(seen[static_cast<size_t>(StressPhysicsShape::Hull)]);
        // The table is by index, so a replacement of the object at an index is of the same shape
        EXPECT_EQ(ShapeOf(5, StressPhysicsShape::Mixed), ShapeOf(5, StressPhysicsShape::Mixed));
    }

}  // namespace BECore::Stress::Tests
