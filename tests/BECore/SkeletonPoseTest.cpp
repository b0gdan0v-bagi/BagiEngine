#include <BECore/Skeleton2D/SkeletonPose.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Common/AllocCheck.h>
#include <cmath>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        /// The sines and cosines of a quarter turn are not exact in float
        constexpr float kTolerance = 1e-5f;
        constexpr float kRoot3Over2 = 0.8660254f;

        void ExpectVec(Vec2 actual, float x, float y) {
            EXPECT_NEAR(actual.x, x, kTolerance);
            EXPECT_NEAR(actual.y, y, kTolerance);
        }

        /// Heading of a vector in degrees, positive from +X toward +Y
        float HeadingDegrees(Vec2 axis) {
            return std::atan2(axis.y, axis.x) * 180.0f / std::numbers::pi_v<float>;
        }

        float Length(Vec2 axis) {
            return std::hypot(axis.x, axis.y);
        }

        /// A parent at the origin and a child 10 along its x axis, to read what the child takes of the parent
        SkeletonData MakePair(SkeletonInherit inherit) {
            SkeletonData data;
            data.bones.resize(2);
            data.bones[0].name = "parent"_intern;
            data.bones[1].name = "child"_intern;
            data.bones[1].parent = 0;
            data.bones[1].x = 10.0f;
            data.bones[1].inherit = inherit;
            return data;
        }

        /// The parent turned by 90 degrees and scaled by 2 both ways: its axes are (0, 2) and (-2, 0)
        SkeletonData MakeTurnedAndScaledPair(SkeletonInherit inherit) {
            SkeletonData data = MakePair(inherit);
            data.bones[0].rotation = 90.0f;
            data.bones[0].scaleX = 2.0f;
            data.bones[0].scaleY = 2.0f;
            return data;
        }

        Span<const Affine2D> WorldOf(SkeletonPose& pose) {
            pose.ComputeWorld();
            return pose.World();
        }

    }  // namespace

    TEST(SkeletonPoseTest, TheSetupPoseIsTheDataExactly) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);

        ASSERT_EQ(pose.Locals().size(), 3u);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].x, 10.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].scaleY, 1.0f);
        ASSERT_EQ(pose.SlotColors().size(), 3u);
        EXPECT_EQ(pose.SlotColors()[ArmSkeleton::kArmSlot].g, 128);
        EXPECT_EQ(pose.SlotAttachments()[ArmSkeleton::kHandSlot], "handMesh"_intern);
        ASSERT_EQ(pose.DrawOrder().size(), 3u);
        for (uint32_t i = 0; i < 3; ++i) {
            EXPECT_EQ(pose.DrawOrder()[i], i);
        }
        // No turn, so every number is exact
        EXPECT_EQ(pose.World()[ArmSkeleton::kShoulder].origin, (Vec2{0.0f, 0.0f}));
        EXPECT_EQ(pose.World()[ArmSkeleton::kElbow].origin, (Vec2{10.0f, 0.0f}));
        EXPECT_EQ(pose.World()[ArmSkeleton::kHand].origin, (Vec2{20.0f, 0.0f}));
        EXPECT_EQ(pose.World()[ArmSkeleton::kHand].axisX, (Vec2{1.0f, 0.0f}));
        EXPECT_EQ(pose.World()[ArmSkeleton::kHand].axisY, (Vec2{0.0f, 1.0f}));
    }

    TEST(SkeletonPoseTest, RotationNinetyTurnsPlusXTowardPlusYDown) {
        SkeletonData data = MakePair(SkeletonInherit::Normal);
        data.bones[0].rotation = 90.0f;
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        ExpectVec(world[0].axisX, 0.0f, 1.0f);
        ExpectVec(world[0].axisY, -1.0f, 0.0f);
        ExpectVec(world[1].origin, 0.0f, 10.0f);
        ExpectVec(world[1].axisX, 0.0f, 1.0f);
    }

    TEST(SkeletonPoseTest, TheAxesOfABoneAreItsRotationPlusEachShear) {
        SkeletonData data;
        data.bones.resize(1);
        data.bones[0].rotation = 30.0f;
        data.bones[0].shearX = 30.0f;
        data.bones[0].scaleX = 2.0f;
        data.bones[0].scaleY = 4.0f;
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        // x axis at 60 degrees, y axis at 30 degrees turned a quarter further
        ExpectVec(world[0].axisX, 1.0f, 2.0f * kRoot3Over2);
        ExpectVec(world[0].axisY, -2.0f, 4.0f * kRoot3Over2);
    }

    TEST(SkeletonPoseTest, ShearYTiltsTheYAxisAndAChildFollowsIt) {
        SkeletonData data = MakePair(SkeletonInherit::Normal);
        data.bones[0].shearY = 90.0f;
        data.bones[1].x = 0.0f;
        data.bones[1].y = 2.0f;
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        ExpectVec(world[0].axisX, 1.0f, 0.0f);
        ExpectVec(world[0].axisY, -1.0f, 0.0f);
        ExpectVec(world[1].origin, -2.0f, 0.0f);
        ExpectVec(world[1].axisY, -1.0f, 0.0f);
    }

    TEST(SkeletonPoseTest, TheScaleOfAParentReachesTheChildsPlaceAndAxes) {
        SkeletonData data = MakePair(SkeletonInherit::Normal);
        data.bones[0].scaleX = 2.0f;
        data.bones[0].scaleY = 3.0f;
        data.bones[1].x = 1.0f;
        data.bones[1].y = 1.0f;
        data.bones[1].scaleX = 5.0f;
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        ExpectVec(world[1].origin, 2.0f, 3.0f);
        ExpectVec(world[1].axisX, 10.0f, 0.0f);
        ExpectVec(world[1].axisY, 0.0f, 3.0f);
    }

    TEST(SkeletonPoseTest, ARotatedChainAddsUpDownTheTree) {
        SkeletonData data = MakeArmSkeleton();
        data.bones[ArmSkeleton::kShoulder].rotation = 90.0f;
        data.bones[ArmSkeleton::kElbow].scaleX = 2.0f;
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        ExpectVec(world[ArmSkeleton::kElbow].origin, 0.0f, 10.0f);
        ExpectVec(world[ArmSkeleton::kElbow].axisX, 0.0f, 2.0f);
        // The hand sits 10 along the elbow's stretched x axis
        ExpectVec(world[ArmSkeleton::kHand].origin, 0.0f, 30.0f);
    }

    TEST(SkeletonPoseTest, NormalTakesTheWholeMapOfTheParent) {
        const SkeletonData data = MakeTurnedAndScaledPair(SkeletonInherit::Normal);
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        ExpectVec(world[1].origin, 0.0f, 20.0f);
        ExpectVec(world[1].axisX, 0.0f, 2.0f);
        ExpectVec(world[1].axisY, -2.0f, 0.0f);
    }

    TEST(SkeletonPoseTest, OnlyTranslationKeepsItsOwnAxesAndTheParentsPlace) {
        SkeletonData data = MakeTurnedAndScaledPair(SkeletonInherit::OnlyTranslation);
        data.bones[1].rotation = 20.0f;
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        ExpectVec(world[1].origin, 0.0f, 20.0f);
        EXPECT_NEAR(HeadingDegrees(world[1].axisX), 20.0f, 1e-3f);
        EXPECT_NEAR(Length(world[1].axisX), 1.0f, kTolerance);
        EXPECT_NEAR(Length(world[1].axisY), 1.0f, kTolerance);
    }

    TEST(SkeletonPoseTest, NoRotationDropsTheParentsTurnAndKeepsItsScale) {
        SkeletonData data = MakeTurnedAndScaledPair(SkeletonInherit::NoRotation);
        data.bones[1].rotation = 20.0f;
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        ExpectVec(world[1].origin, 0.0f, 20.0f);
        // The world rotation is its own 20 degrees, at the parent's scale of 2
        EXPECT_NEAR(HeadingDegrees(world[1].axisX), 20.0f, 1e-3f);
        EXPECT_NEAR(Length(world[1].axisX), 2.0f, kTolerance);
        ExpectVec(world[1].axisY, -2.0f * std::sin(20.0f * std::numbers::pi_v<float> / 180.0f), 2.0f * std::cos(20.0f * std::numbers::pi_v<float> / 180.0f));
    }

    TEST(SkeletonPoseTest, NoRotationKeepsAnUnevenScaleOfTheParentAlongItsOwnAxes) {
        SkeletonData data = MakePair(SkeletonInherit::NoRotation);
        data.bones[0].rotation = 90.0f;
        data.bones[0].scaleX = 2.0f;
        data.bones[0].scaleY = 4.0f;
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        ExpectVec(world[1].axisX, 2.0f, 0.0f);
        ExpectVec(world[1].axisY, 0.0f, 4.0f);
    }

    TEST(SkeletonPoseTest, NoRotationKeepsTheShearOfTheParent) {
        SkeletonData data = MakePair(SkeletonInherit::NoRotation);
        data.bones[0].shearY = 30.0f;
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        ExpectVec(world[1].axisX, 1.0f, 0.0f);
        ExpectVec(world[1].axisY, -0.5f, kRoot3Over2);
    }

    TEST(SkeletonPoseTest, NoScaleDropsTheParentsScaleAndKeepsItsTurn) {
        SkeletonData data = MakeTurnedAndScaledPair(SkeletonInherit::NoScale);
        data.bones[1].scaleX = 3.0f;
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        // The place still goes through the parent's whole map
        ExpectVec(world[1].origin, 0.0f, 20.0f);
        // Its own scale of 3 along the parent's heading of 90 degrees
        ExpectVec(world[1].axisX, 0.0f, 3.0f);
        ExpectVec(world[1].axisY, -1.0f, 0.0f);
    }

    TEST(SkeletonPoseTest, NoScaleKeepsTheShearOfTheParent) {
        SkeletonData data = MakePair(SkeletonInherit::NoScale);
        data.bones[0].scaleX = 2.0f;
        data.bones[0].scaleY = 3.0f;
        data.bones[0].shearY = 30.0f;
        SkeletonPose pose(data);
        const Span<const Affine2D> world = WorldOf(pose);

        ExpectVec(world[1].axisX, 1.0f, 0.0f);
        ExpectVec(world[1].axisY, -0.5f, kRoot3Over2);
    }

    TEST(SkeletonPoseTest, AParentAxisOfZeroLengthLeavesTheChildItsLocalAxesAndNoNaN) {
        for (const SkeletonInherit inherit : {SkeletonInherit::OnlyTranslation, SkeletonInherit::NoRotation, SkeletonInherit::NoScale}) {
            SkeletonData data = MakePair(inherit);
            data.bones[0].x = 5.0f;
            data.bones[0].scaleX = 0.0f;
            data.bones[1].rotation = 20.0f;
            SkeletonPose pose(data);
            const Span<const Affine2D> world = WorldOf(pose);

            // The place goes through the flattened parent, whose x axis is gone: only its origin is left of the 10
            ExpectVec(world[1].origin, 5.0f, 0.0f);
            EXPECT_NEAR(HeadingDegrees(world[1].axisX), 20.0f, 1e-3f);
            EXPECT_NEAR(Length(world[1].axisX), 1.0f, kTolerance);
            EXPECT_NEAR(Length(world[1].axisY), 1.0f, kTolerance);
        }
    }

    TEST(SkeletonPoseTest, ResetToSetupDropsEditsAndRecomputingGivesTheSetupBack) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        pose.Locals()[ArmSkeleton::kShoulder].rotation = 45.0f;
        pose.SlotColors()[ArmSkeleton::kArmSlot] = Color{1, 2, 3, 4};
        pose.SlotAttachments()[ArmSkeleton::kArmSlot] = PoolString{};
        pose.DrawOrder()[0] = 2;
        pose.ComputeWorld();
        EXPECT_NE(pose.World()[ArmSkeleton::kHand].origin.y, 0.0f);

        pose.ResetToSetup();
        pose.ComputeWorld();

        EXPECT_EQ(pose.Locals()[ArmSkeleton::kShoulder].rotation, 0.0f);
        EXPECT_EQ(pose.SlotColors()[ArmSkeleton::kArmSlot].r, 255);
        EXPECT_EQ(pose.SlotAttachments()[ArmSkeleton::kArmSlot], "armSprite"_intern);
        EXPECT_EQ(pose.DrawOrder()[0], 0u);
        EXPECT_EQ(pose.World()[ArmSkeleton::kHand].origin, (Vec2{20.0f, 0.0f}));
    }

    TEST(SkeletonPoseTest, ResettingAndComputingAllocateNothing) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        ExpectNoAllocations([&] {
            pose.Locals()[ArmSkeleton::kElbow].rotation = 30.0f;
            pose.ComputeWorld();
            pose.ResetToSetup();
            pose.ComputeWorld();
        });
    }

}  // namespace BECore::Tests
