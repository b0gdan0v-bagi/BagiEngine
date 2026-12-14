// Where a 3D body stands: the pose composed from the local transforms with Jolt's math, the refusals, and the write back into a transform.

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <cmath>
#include <cstring>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kHandTolerance = 1.0e-5f;
        constexpr int kRoundTrips = 1000;
        constexpr float kHalfRoot = 0.70710678f;
        constexpr float kRoundTripDrift = 5.0e-3f;

        /// Three nodes turned a quarter about X, Y and Z, scaled 2, 0.5 and 1.5, with a body below them
        constexpr StringView kChain = R"(
            <node name="A"><components><component type="TransformComponent" x="1" y="2" z="3" scaleX="2" scaleY="2" scaleZ="2"><rotation x="0.70710678" y="0" z="0" w="0.70710678"/></component></components>
              <children><node name="B"><components><component type="TransformComponent" x="0" y="1" z="0" scaleX="0.5" scaleY="0.5" scaleZ="0.5"><rotation x="0" y="0.70710678" z="0" w="0.70710678"/></component></components>
                <children><node name="C"><components><component type="TransformComponent" x="1" y="0" z="0" scaleX="1.5" scaleY="1.5" scaleZ="1.5"><rotation x="0" y="0" z="0.70710678" w="0.70710678"/></component></components>
                  <children><node name="Body"><components><component type="TransformComponent" x="1" y="1" z="1"/></components></node></children></node></children></node></children></node>)";

        class PhysicsPose3DTest : public PhysicsScene3DTest {
        protected:
            TransformComponent& TransformOf(StringView name) const {
                return Require(Node(name).FindTransform());
            }

            PhysicsFrame3D AboveOf(StringView name) const {
                return Require(ComposeAbove3D(Node(name)));
            }

            static bool SameBits(const BodyPose3D& left, const BodyPose3D& right) {
                return std::memcmp(&left.position, &right.position, sizeof(float) * 3) == 0 && std::memcmp(&left.rotation, &right.rotation, sizeof(float) * 4) == 0;
            }
        };

    }  // namespace

    TEST_F(PhysicsPose3DTest, AChainOfTurnsAndScalesComposesToTheNumbersWorkedOutByHand) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, kChain)));
        const PhysicsFrame3D above = AboveOf("Body");

        // C stands at (1, 3, 5) with the turn X * Y * Z and the scale 1.5; the body is one step along each axis of C
        EXPECT_NEAR(above.position.GetX(), 1.0f, kHandTolerance);
        EXPECT_NEAR(above.position.GetY(), 3.0f, kHandTolerance);
        EXPECT_NEAR(above.position.GetZ(), 5.0f, kHandTolerance);
        EXPECT_NEAR(above.scale, 1.5f, kHandTolerance);

        const BodyPose3D pose = ComposePose3D(ReadBodyInputs3D(TransformOf("Body"), above));
        EXPECT_NEAR(pose.position.GetX(), 2.5f, kHandTolerance);
        EXPECT_NEAR(pose.position.GetY(), 1.5f, kHandTolerance);
        EXPECT_NEAR(pose.position.GetZ(), 6.5f, kHandTolerance);
        const JPH::Vec3 turnedX = pose.rotation * JPH::Vec3(1.0f, 0.0f, 0.0f);
        const JPH::Vec3 turnedY = pose.rotation * JPH::Vec3(0.0f, 1.0f, 0.0f);
        EXPECT_NEAR(turnedX.GetZ(), 1.0f, kHandTolerance);
        EXPECT_NEAR(turnedX.GetX(), 0.0f, kHandTolerance);
        EXPECT_NEAR(turnedY.GetY(), -1.0f, kHandTolerance);

        const BodyPose3D again = ComposePose3D(ReadBodyInputs3D(TransformOf("Body"), AboveOf("Body")));
        EXPECT_TRUE(SameBits(pose, again));
    }

    TEST_F(PhysicsPose3DTest, ThePositionOfTheNodeIsTheOriginAndTheUnitsPerMetreDivideIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, kChain)));
        const PhysicsBodyInputs3D inputs = ReadBodyInputs3D(TransformOf("Body"), AboveOf("Body"));
        const BodyPose3D scene = ComposePose3D(inputs);
        const BodyPose3D metres = Require(ToBodyPose3D(inputs, 2.0f));
        EXPECT_NEAR(metres.position.GetX(), scene.position.GetX() * 0.5f, kHandTolerance);
        EXPECT_NEAR(metres.position.GetY(), scene.position.GetY() * 0.5f, kHandTolerance);
        EXPECT_NEAR(metres.position.GetZ(), scene.position.GetZ() * 0.5f, kHandTolerance);
        EXPECT_TRUE(metres.rotation == scene.rotation);
    }

    TEST_F(PhysicsPose3DTest, APlaceWrittenBackIsReadAgainAsItWasAndWritingItTwiceChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, kChain)));
        TransformComponent& transform = TransformOf("Body");
        const PhysicsFrame3D above = AboveOf("Body");
        const BodyPose3D first = ComposePose3D(ReadBodyInputs3D(transform, above));

        WritePose3D(above, first, transform);
        const Vec3 position = transform.GetPosition();
        const Quat rotation = transform.GetRotation();
        WritePose3D(above, first, transform);
        EXPECT_TRUE(transform.GetPosition() == position);
        EXPECT_TRUE(transform.GetRotation() == rotation);

        const BodyPose3D read = ComposePose3D(ReadBodyInputs3D(transform, above));
        EXPECT_NEAR((read.position - first.position).Length(), 0.0f, kHandTolerance);
        EXPECT_NEAR(std::abs(read.rotation.Dot(first.rotation)), 1.0f, kHandTolerance);
    }

    TEST_F(PhysicsPose3DTest, FeedingTheWrittenPoseBackAThousandTimesStaysNearTheStart) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, kChain)));
        TransformComponent& transform = TransformOf("Body");
        const PhysicsFrame3D above = AboveOf("Body");
        const BodyPose3D first = ComposePose3D(ReadBodyInputs3D(transform, above));

        // The round trip rounds by about one ulp a turn, so it is no fixed point; nothing feeds a written pose back into a world, and this
        // pins that no step of it grows the error
        BodyPose3D pose = first;
        for (int trip = 0; trip < kRoundTrips; ++trip) {
            WritePose3D(above, pose, transform);
            pose = ComposePose3D(ReadBodyInputs3D(transform, above));
        }
        EXPECT_NEAR((pose.position - first.position).Length(), 0.0f, kRoundTripDrift);
        EXPECT_NEAR(std::abs(pose.rotation.Dot(first.rotation)), 1.0f, kRoundTripDrift);
        EXPECT_TRUE(pose.rotation.IsNormalized());
    }

    TEST_F(PhysicsPose3DTest, AWriteKeepsTheWholeRotationAndNotAHeading) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, kChain)));
        TransformComponent& transform = TransformOf("Body");
        const PhysicsFrame3D above = AboveOf("Body");
        const JPH::Quat tilted = JPH::Quat::sRotation(JPH::Vec3(1.0f, 1.0f, 0.0f).Normalized(), 1.0f);
        WritePose3D(above, {above.Apply(JPH::Vec3(0.0f, 0.0f, 0.0f)), above.rotation * tilted}, transform);
        const Quat written = transform.GetRotation();
        EXPECT_NEAR(written.x, tilted.GetX(), kHandTolerance * 10.0f);
        EXPECT_NEAR(written.y, tilted.GetY(), kHandTolerance * 10.0f);
        EXPECT_NEAR(written.z, tilted.GetZ(), kHandTolerance * 10.0f);
        EXPECT_NEAR(written.w, tilted.GetW(), kHandTolerance * 10.0f);
        EXPECT_NEAR(transform.GetPosition().x, 0.0f, kHandTolerance * 10.0f);
    }

    TEST_F(PhysicsPose3DTest, AScaleAboveThatIsUnevenNegativeOrOutOfReachRefuses) {
        const auto holder = [](StringView scale) {
            return Format(
                R"({}<node name="Holder"><components><component type="TransformComponent" {}/></components><children><node name="Body"><components><component type="TransformComponent"/></components></node></children></node>)",
                kWorld3D, scale);
        };
        const auto composes = [this, &holder](StringView scale) {
            EXPECT_NO_FATAL_FAILURE(Load(holder(scale)));
            return ComposeAbove3D(Node("Body")).has_value();
        };
        EXPECT_TRUE(composes(R"(scaleX="2" scaleY="2" scaleZ="2")"));
        EXPECT_FALSE(composes(R"(scaleX="2" scaleY="2" scaleZ="1")"));
        EXPECT_FALSE(composes(R"(scaleX="2" scaleY="1" scaleZ="2")"));
        EXPECT_FALSE(composes(R"(scaleX="-1" scaleY="-1" scaleZ="-1")"));
        EXPECT_FALSE(composes(R"(scaleX="0" scaleY="0" scaleZ="0")"));
        EXPECT_FALSE(composes(R"(scaleX="1e7" scaleY="1e7" scaleZ="1e7")"));
        EXPECT_FALSE(composes(R"(scaleX="1e-7" scaleY="1e-7" scaleZ="1e-7")"));
    }

    TEST_F(PhysicsPose3DTest, APlaceBeyondReachOrNotANumberRefuses) {
        PhysicsBodyInputs3D inputs;
        EXPECT_TRUE(ToBodyPose3D(inputs, 1.0f).has_value());

        inputs.position = {PhysicsLimits::kMaxMetres * 2.0f, 0.0f, 0.0f};
        EXPECT_FALSE(ToBodyPose3D(inputs, 1.0f).has_value());
        EXPECT_TRUE(ToBodyPose3D(inputs, 4.0f).has_value());

        inputs.position = {0.0f, 0.0f, -PhysicsLimits::kMaxMetres * 2.0f};
        EXPECT_FALSE(ToBodyPose3D(inputs, 1.0f).has_value());

        inputs.position = {0.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f};
        EXPECT_FALSE(ToBodyPose3D(inputs, 1.0f).has_value());
    }

    TEST_F(PhysicsPose3DTest, ARotationThatIsNoTurnIsTheIdentity) {
        PhysicsBodyInputs3D inputs;
        inputs.rotation = {0.0f, 0.0f, 0.0f, 0.0f};
        EXPECT_TRUE(ComposePose3D(inputs).rotation == JPH::Quat::sIdentity());
        inputs.rotation = {std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 1.0f};
        EXPECT_TRUE(ComposePose3D(inputs).rotation == JPH::Quat::sIdentity());
        inputs.rotation = {0.0f, kHalfRoot * 3.0f, 0.0f, kHalfRoot * 3.0f};
        EXPECT_TRUE(ComposePose3D(inputs).rotation.IsNormalized());
    }

    TEST_F(PhysicsPose3DTest, ABodyWithoutAWorldStandsWhereTheComponentsPutItAndADynamicOneUnderAMovingOneDoesNot) {
        const String scene = Format(R"({}<node name="Mover"><components><component type="TransformComponent" x="4"/><component type="RigidBodyComponent" bodyType="Kinematic"/></components>
            <children><node name="Child"><components><component type="TransformComponent" y="2"/></components></node></children></node>)",
                                    kWorld3D);
        ASSERT_NO_FATAL_FAILURE(Load(scene));
        const Optional<PhysicsBodyPlace3D> fixedChild = PlaceBodyWithoutWorld3D(Node("Child"), false, 1.0f);
        ASSERT_TRUE(fixedChild.has_value());
        EXPECT_NEAR(fixedChild->pose.position.GetX(), 4.0f, kHandTolerance);
        EXPECT_NEAR(fixedChild->pose.position.GetY(), 2.0f, kHandTolerance);
        EXPECT_FALSE(PlaceBodyWithoutWorld3D(Node("Child"), true, 1.0f).has_value());
        EXPECT_TRUE(PlaceBodyWithoutWorld3D(Node("Mover"), true, 1.0f).has_value());
    }

}  // namespace BECore::Tests
