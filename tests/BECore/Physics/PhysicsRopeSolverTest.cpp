#include <Physics/Jolt/Rope/RopeSolver3D.h>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kStepSeconds = 1.0f / 60.0f;
        constexpr float kGravity = 9.81f;
        constexpr uint32_t kSegments = 16;
        constexpr float kLength = 1.2f;
        constexpr float kRest = kLength / kSegments;
        constexpr uint32_t kLast = kSegments;
        constexpr int kSettleSteps = 600;
        constexpr float kDamping = 2.0f;
        /// The share of its length a segment may be off by
        constexpr float kStretchTolerance = 0.01f;
        constexpr float kPlaceTolerance = 0.01f;

        JPH::Vec3 NoPush(const JPH::Vec3& /*point*/) {
            return JPH::Vec3::sZero();
        }

        RopeStep3D MakeStep() {
            RopeStep3D step;
            step.gravity = JPH::Vec3(0.0f, -kGravity, 0.0f);
            step.seconds = kStepSeconds;
            step.damping = kDamping;
            return step;
        }

        /// A rope of kSegments from the origin along @p direction; @p sag bends its middle down, so that a slack rope has a side to fall to
        RopeSolver3D MakeRope(const JPH::Vec3& direction, float sag = 0.0f) {
            Vector<JPH::Vec3> points;
            for (uint32_t i = 0; i <= kSegments; ++i) {
                const float middle = static_cast<float>(i < kSegments - i ? i : kSegments - i);
                points.push_back(direction * (kRest * static_cast<float>(i)) - JPH::Vec3(0.0f, sag * middle, 0.0f));
            }
            const Vector<float> lengths(kSegments, kRest);
            RopeSolver3D rope;
            rope.Lay({points.data(), points.size()}, {lengths.data(), lengths.size()});
            return rope;
        }

        void Simulate(RopeSolver3D& rope, const RopeStep3D& step, int steps = kSettleSteps) {
            for (int i = 0; i < steps; ++i) {
                rope.Step(step, NoPush);
            }
        }

        void ExpectLengths(const RopeSolver3D& rope, float length) {
            const Span<const JPH::Vec3> positions = rope.GetPositions();
            for (uint32_t i = 0; i < kSegments; ++i) {
                EXPECT_NEAR((positions[i + 1] - positions[i]).Length(), length, length * kStretchTolerance) << "segment " << i;
            }
        }

        float LowestHeight(const RopeSolver3D& rope) {
            float lowest = rope.GetPositions()[0].GetY();
            for (const JPH::Vec3& position : rope.GetPositions()) {
                lowest = position.GetY() < lowest ? position.GetY() : lowest;
            }
            return lowest;
        }

    }  // namespace

    TEST(PhysicsRopeSolverTest, ARopeBetweenTwoPinsSettlesToASymmetricSag) {
        constexpr float kSpan = 0.8f;
        RopeSolver3D rope = MakeRope(JPH::Vec3::sAxisX(), 0.01f);
        rope.HoldEnd(0, JPH::Vec3::sZero());
        rope.HoldEnd(kLast, JPH::Vec3(kSpan, 0.0f, 0.0f));
        Simulate(rope, MakeStep());

        ExpectLengths(rope, kRest);
        const Span<const JPH::Vec3> positions = rope.GetPositions();
        for (uint32_t i = 0; i <= kSegments; ++i) {
            EXPECT_NEAR(positions[i].GetY(), positions[kSegments - i].GetY(), kPlaceTolerance) << "particle " << i;
            EXPECT_NEAR(positions[i].GetX(), kSpan - positions[kSegments - i].GetX(), kPlaceTolerance) << "particle " << i;
        }
        // Half the length hangs over half the span: a V would reach sqrt(0.6^2 - 0.4^2), a curve a little less
        EXPECT_LT(LowestHeight(rope), -0.35f);
        EXPECT_GT(LowestHeight(rope), -0.45f);
    }

    TEST(PhysicsRopeSolverTest, AFreeEndFallsAndComesToRestStraightDown) {
        RopeSolver3D rope = MakeRope(JPH::Vec3::sAxisX());
        rope.HoldEnd(0, JPH::Vec3::sZero());
        Simulate(rope, MakeStep());

        ExpectLengths(rope, kRest);
        EXPECT_NEAR(rope.GetPositions()[kLast].GetX(), 0.0f, kPlaceTolerance);
        EXPECT_NEAR(rope.GetPositions()[kLast].GetY(), -kLength, kPlaceTolerance);
    }

    TEST(PhysicsRopeSolverTest, AStifferRopeSagsLess) {
        const auto tipHeight = [](float stiffness) {
            RopeSolver3D rope = MakeRope(JPH::Vec3::sAxisX());
            rope.HoldEnd(0, JPH::Vec3::sZero(), JPH::Vec3::sAxisX());
            RopeStep3D step = MakeStep();
            step.stiffness = stiffness;
            Simulate(rope, step);
            return rope.GetPositions()[kLast].GetY();
        };
        const float limp = tipHeight(0.0f);
        const float half = tipHeight(0.5f);
        const float stiff = tipHeight(1.0f);
        EXPECT_GT(half, limp + kPlaceTolerance);
        EXPECT_GT(stiff, half + kPlaceTolerance);
    }

    TEST(PhysicsRopeSolverTest, AClampedEndLeavesAlongItsAxisUntilLetGo) {
        RopeSolver3D rope = MakeRope(JPH::Vec3::sAxisX());
        rope.HoldEnd(kLast, JPH::Vec3::sZero(), JPH::Vec3::sAxisZ());
        Simulate(rope, MakeStep());
        const JPH::Vec3 leaving = rope.GetPositions()[kLast - 1] - rope.GetPositions()[kLast];
        EXPECT_TRUE(leaving.IsClose(JPH::Vec3(0.0f, 0.0f, kRest), 1e-8f));

        rope.HoldEnd(kLast, JPH::Vec3::sZero());
        Simulate(rope, MakeStep());
        EXPECT_NEAR(rope.GetPositions()[kLast - 1].GetY(), -kRest, kPlaceTolerance);

        rope.HoldEnd(kLast, JPH::Vec3::sZero(), JPH::Vec3::sAxisZ());
        rope.ReleaseEnd(kLast);
        Simulate(rope, MakeStep(), 30);
        EXPECT_LT(rope.GetPositions()[kLast - 1].GetY(), -0.5f) << "neither the end nor the neighbour of its clamp is held any more";
    }

    TEST(PhysicsRopeSolverTest, AMovedPinDragsTheChain) {
        RopeSolver3D rope = MakeRope(-JPH::Vec3::sAxisY());
        constexpr int kSwingSteps = 20;
        constexpr float kSpeed = 3.0f;
        JPH::Vec3 pin = JPH::Vec3::sZero();
        for (int i = 0; i < 10 * kSwingSteps; ++i) {
            const float direction = (i / kSwingSteps) % 2 == 0 ? 1.0f : -1.0f;
            pin += JPH::Vec3(direction * kSpeed * kStepSeconds, 0.0f, 0.0f);
            rope.HoldEnd(0, pin);
            rope.Step(MakeStep(), NoPush);

            ASSERT_TRUE(rope.GetPositions()[0] == pin);
            for (const JPH::Vec3& position : rope.GetPositions()) {
                ASSERT_FALSE(position.IsNaN()) << "step " << i;
                ASSERT_LE((position - pin).Length(), kLength * (1.0f + kStretchTolerance)) << "step " << i;
            }
        }
        EXPECT_LT(rope.GetPositions()[kLast].GetY(), -0.5f) << "the chain trails behind, it does not fly apart";
    }

    TEST(PhysicsRopeSolverTest, PinsFartherApartThanTheLengthStretchTheRopeEvenly) {
        constexpr float kSpan = 1.5f;
        RopeSolver3D rope = MakeRope(JPH::Vec3::sAxisX());
        rope.HoldEnd(0, JPH::Vec3::sZero());
        rope.HoldEnd(kLast, JPH::Vec3(kSpan, 0.0f, 0.0f));
        Simulate(rope, MakeStep());

        ExpectLengths(rope, kSpan / kSegments);
    }

    TEST(PhysicsRopeSolverTest, TheSameStepsGiveTheSameBits) {
        const auto run = [] {
            RopeSolver3D rope = MakeRope(JPH::Vec3::sAxisX(), 0.01f);
            rope.HoldEnd(0, JPH::Vec3::sZero(), JPH::Vec3::sAxisY());
            rope.HoldEnd(kLast, JPH::Vec3(0.7f, 0.1f, 0.2f));
            RopeStep3D step = MakeStep();
            step.stiffness = 0.5f;
            Simulate(rope, step, 120);
            Vector<float> bits;
            for (const JPH::Vec3& position : rope.GetPositions()) {
                bits.push_back(position.GetX());
                bits.push_back(position.GetY());
                bits.push_back(position.GetZ());
            }
            return bits;
        };
        const Vector<float> first = run();
        const Vector<float> second = run();
        ASSERT_EQ(first.size(), second.size());
        EXPECT_EQ(std::memcmp(first.data(), second.data(), first.size() * sizeof(float)), 0);
    }

    TEST(PhysicsRopeSolverTest, ThePushOfTheColliderHoldsTheRopeAndFrictionStopsItsSlide) {
        // A slope going down to +x, gentle enough for a friction of 1 to hold on it
        const JPH::Vec3 normal = JPH::Vec3(0.2f, 1.0f, 0.0f).Normalized();
        const auto slope = [normal](const JPH::Vec3& point) {
            const float depth = -point.Dot(normal);
            return depth > 0.0f ? normal * depth : JPH::Vec3::sZero();
        };
        const auto slide = [&](float friction) {
            RopeSolver3D rope = MakeRope(JPH::Vec3::sAxisZ());
            RopeStep3D step = MakeStep();
            step.damping = 0.0f;
            step.friction = friction;
            for (int i = 0; i < 60; ++i) {
                rope.Step(step, slope);
            }
            for (const JPH::Vec3& position : rope.GetPositions()) {
                EXPECT_GT(position.Dot(normal), -kPlaceTolerance) << "a particle went through the slope";
            }
            return rope.GetPositions()[0].GetX();
        };
        EXPECT_GT(slide(0.0f), 0.5f);
        EXPECT_NEAR(slide(1.0f), 0.0f, kPlaceTolerance);
    }

}  // namespace BECore::Tests
