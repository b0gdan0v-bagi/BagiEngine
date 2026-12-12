// The joints of a 3D world: what a joint component makes of the bodies it names, and what becomes of it as they come, go and move.

#include <BECore/Logger/LogEvent.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <Common/LogRecorder.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/Components/WeldJointComponent.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kStillWorld = R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent"><gravity x="0" y="0" z="0"/></component></components></node>)";

        /// How far a point of a joint may be from where the joint holds it
        constexpr float kHeld = 0.02f;
        /// The dot of two turns that are the same, short of 1 by what the solver leaves
        constexpr float kSameTurn = 0.999f;

        constexpr float kHalfTurnSine = 0.70710678f;

        /// A static body with no collider, which only a joint can name
        String PivotNode(StringView name, float x, float y) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RigidBodyComponent" bodyType="Static"/></components></node>)", name, x,
                          y);
        }

        /// A dynamic ball at (@p x, @p y, 0), with the attributes @p body of its body and the elements @p fields under it
        String BobNode(StringView name, float x, float y, StringView body = {}, StringView fields = {}, StringView rotation = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}">{}</component><component type="RigidBodyComponent" {}>{}</component>
                <component type="SphereColliderComponent" radius="0.25"/></components></node>)",
                          name, x, y, rotation, body, fields);
        }

        String JointNode(StringView type, StringView name, StringView bodyA, StringView bodyB, StringView children = {}) {
            return Format(R"(<node name="{}"><components><component type="{}" bodyA="{}" bodyB="{}">{}</component></components></node>)", name, type, bodyA, bodyB, children);
        }

        String HingeNode(StringView name, StringView bodyA, StringView bodyB, StringView children = {}) {
            return JointNode("RevoluteJointComponent", name, bodyA, bodyB, children);
        }

        String WeldNode(StringView name, StringView bodyA, StringView bodyB, StringView children = {}) {
            return JointNode("WeldJointComponent", name, bodyA, bodyB, children);
        }

        /// A pivot at (0, 5, 0) and a ball hanging a metre below it on a hinge, which is at rest from the start
        String HangingBob() {
            return Format("{}{}{}{}", kWorld3D, PivotNode("Pivot", 0.0f, 5.0f), BobNode("Bob", 0.0f, 4.0f), HingeNode("Hinge", "Pivot", "Bob", R"(<anchorB x="0" y="1" z="0"/>)"));
        }

        class PhysicsJoint3DTest : public PhysicsScene3DTest {
        protected:
            /// How many constraints the built world holds
            size_t Constraints() const {
                return JoltSystem().GetConstraints().size();
            }

            JPH::BodyID BodyOf(StringView node) const {
                return Physics3D().GetState().bodies.Get(Component<RigidBodyComponent>(node)).body;
            }

            JPH::Vec3 PositionOfBody(StringView node) const {
                return JoltSystem().GetBodyInterface().GetPosition(BodyOf(node));
            }

            JPH::Quat TurnOfBody(StringView node) const {
                return JoltSystem().GetBodyInterface().GetRotation(BodyOf(node));
            }

            bool IsAwake(StringView node) const {
                return Component<RigidBodyComponent>(node).IsAwake();
            }

            /// The point @p anchor of the body of @p node in the scene
            JPH::Vec3 PointOfBody(StringView node, const JPH::Vec3& anchor) const {
                return PositionOfBody(node) + TurnOfBody(node) * anchor;
            }

            /// The turn of @p second as @p first sees it
            JPH::Quat Against(StringView first, StringView second) const {
                return TurnOfBody(first).Conjugated() * TurnOfBody(second);
            }

            /// Turns the node of @p node by 30 degrees about Z
            void TurnNode(StringView node) const {
                Require(Node(node).FindTransform()).SetRotation({0.0f, 0.0f, 0.25881905f, 0.96592583f});
            }

            void Remove(StringView node) const {
                SceneNode& child = Node(node);
                Require(child.GetParent()).RemoveChild(&child);
            }
        };

    }  // namespace

    TEST_F(PhysicsJoint3DTest, ABobOnAHingeAboutATiltedAxisKeepsItsDistanceToAPivotWithNoCollider) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, PivotNode("Pivot", 0.0f, 5.0f), BobNode("Bob", 1.0f, 5.0f),
                                            HingeNode("Hinge", "Pivot", "Bob", R"(<axis x="0" y="0.5" z="1"/><anchorB x="-1" y="0" z="0"/>)"))));
        const JPH::Vec3 pivot(0.0f, 5.0f, 0.0f);
        const JPH::Vec3 axis = JPH::Vec3(0.0f, 0.5f, 1.0f).Normalized();

        float lowest = 5.0f;
        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            Step();
            const JPH::Vec3 arm = PositionOfBody("Bob") - pivot;
            ASSERT_NEAR(arm.Length(), 1.0f, kHeld) << "step " << i;
            ASSERT_NEAR(arm.Dot(axis), 0.0f, kHeld) << "step " << i;
            lowest = eastl::min(lowest, PositionOfBody("Bob").GetY());
        }

        EXPECT_LT(lowest, 4.2f);
        EXPECT_EQ(Constraints(), 1u);
    }

    TEST_F(PhysicsJoint3DTest, AWeldKeepsThePlaceAndTheTurnOfTwoFallingBodiesAuthoredTurnedAgainstEachOther) {
        const String turned = Format(R"(<rotation x="0" y="0" z="{}" w="{}"/>)", kHalfTurnSine, kHalfTurnSine);
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}", kWorld3D, BobNode("A", 0.0f, 10.0f, {}, R"(<linearVelocity x="0" y="0" z="2"/>)"), BobNode("B", 1.0f, 10.0f, {}, R"(<angularVelocity x="0" y="3" z="0"/>)", turned),
                        WeldNode("Weld", "A", "B", R"(<anchorA x="0.5" y="0" z="0"/><anchorB x="0" y="0.5" z="0"/>)"))));
        Step();
        const JPH::Quat zero(0.0f, 0.0f, kHalfTurnSine, kHalfTurnSine);

        Step(kStepsPerSecond);

        const JPH::Vec3 apart = TurnOfBody("A").InverseRotate(PositionOfBody("B") - PositionOfBody("A"));
        EXPECT_NEAR(apart.GetX(), 1.0f, kHeld);
        EXPECT_NEAR(apart.GetY(), 0.0f, kHeld);
        EXPECT_NEAR(apart.GetZ(), 0.0f, kHeld);
        EXPECT_GT(std::abs(Against("A", "B").Dot(zero)), kSameTurn);
        EXPECT_LT(PositionOfBody("A").GetY(), 8.0f);
        EXPECT_EQ(Constraints(), 1u);
    }

    TEST_F(PhysicsJoint3DTest, ARemovedBodyDropsTheJointAndOneOfTheSameNameBringsItBack) {
        ASSERT_NO_FATAL_FAILURE(Load(HangingBob()));
        Step();
        ASSERT_EQ(Constraints(), 1u);

        Remove("Bob");
        EXPECT_EQ(Constraints(), 0u);
        Step(4);
        EXPECT_EQ(Constraints(), 0u);

        Insert(BobNode("Bob", 0.0f, 4.0f));
        Step(kStepsPerSecond);

        EXPECT_EQ(Constraints(), 1u);
        EXPECT_NEAR((PointOfBody("Bob", {0.0f, 1.0f, 0.0f}) - JPH::Vec3(0.0f, 5.0f, 0.0f)).Length(), 0.0f, kHeld);
    }

    TEST_F(PhysicsJoint3DTest, ADisabledBodyOrJointHasNoConstraintAndEnablingRestoresItWithTheSameZero) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kStillWorld, BobNode("A", 0.0f, 0.0f), BobNode("B", 1.0f, 0.0f), WeldNode("Weld", "A", "B", R"(<anchorA x="1" y="0" z="0"/>)"))));
        Step();
        ASSERT_EQ(Constraints(), 1u);

        RigidBodyComponent& body = Component<RigidBodyComponent>("B");
        body.SetEnabled(false);
        EXPECT_EQ(Constraints(), 0u);
        TurnNode("B");
        Step(4);
        EXPECT_EQ(Constraints(), 0u);
        body.SetEnabled(true);
        Step(2 * kStepsPerSecond);
        EXPECT_EQ(Constraints(), 1u);
        EXPECT_GT(std::abs(Against("A", "B").Dot(JPH::Quat::sIdentity())), kSameTurn);

        WeldJointComponent& weld = Component<WeldJointComponent>("Weld");
        weld.SetEnabled(false);
        Step();
        EXPECT_EQ(Constraints(), 0u);
        TurnNode("B");
        Step();
        weld.SetEnabled(true);
        Step(2 * kStepsPerSecond);
        EXPECT_EQ(Constraints(), 1u);
        EXPECT_GT(std::abs(Against("A", "B").Dot(JPH::Quat::sIdentity())), kSameTurn);
    }

    TEST_F(PhysicsJoint3DTest, RemovingAJointWakesItsSleepingBobAndItFalls) {
        ASSERT_NO_FATAL_FAILURE(Load(HangingBob()));
        Step(2 * kStepsPerSecond);
        ASSERT_FALSE(IsAwake("Bob"));
        ASSERT_NEAR(PositionOfBody("Bob").GetY(), 4.0f, kHeld);

        Remove("Hinge");
        EXPECT_TRUE(IsAwake("Bob"));
        Step(kStepsPerSecond / 2);

        EXPECT_LT(PositionOfBody("Bob").GetY(), 3.0f);
        EXPECT_EQ(Constraints(), 0u);
    }

    TEST_F(PhysicsJoint3DTest, ATeleportedStaticPivotTakesItsSleepingBobWithIt) {
        ASSERT_NO_FATAL_FAILURE(Load(HangingBob()));
        Step(2 * kStepsPerSecond);
        ASSERT_FALSE(IsAwake("Bob"));

        Require(Node("Pivot").FindTransform()).SetPosition({3.0f, 5.0f, 0.0f});
        Step(kStepsPerSecond);

        EXPECT_NEAR((PointOfBody("Bob", {0.0f, 1.0f, 0.0f}) - JPH::Vec3(3.0f, 5.0f, 0.0f)).Length(), 0.0f, kHeld);
    }

    TEST_F(PhysicsJoint3DTest, AColliderThatMovesTheCentreOfMassLeavesTheAnchorWhereItWas) {
        ASSERT_NO_FATAL_FAILURE(Load(HangingBob()));
        Step(2 * kStepsPerSecond);

        SphereColliderComponent& collider = Component<SphereColliderComponent>("Bob");
        ASSERT_TRUE(SetProperty(TypedRef::Of(collider), "offset.x", PropertyValue(0.5), {}).has_value());
        collider.OnPropertyWritten("offset");
        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            Step();
            ASSERT_NEAR((PointOfBody("Bob", {0.0f, 1.0f, 0.0f}) - JPH::Vec3(0.0f, 5.0f, 0.0f)).Length(), 0.0f, kHeld) << "step " << i;
        }
    }

    TEST_F(PhysicsJoint3DTest, ATargetWithoutABodyAndAMissingOneMakeNoJointAndOneErrorEach) {
        constexpr StringView kBare = R"(<node name="Bare"><components><component type="TransformComponent"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld3D, BobNode("Bob", 0.0f, 4.0f), kBare, HingeNode("NoBody", "Bare", "Bob"), WeldNode("NoNode", "Bob", "Nowhere"))));
        LogRecorder log;

        Step(4);
        LogEvent::Flush();

        EXPECT_EQ(Constraints(), 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"NoBody", "holds no RigidBodyComponent"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"NoNode", "names no node ('Nowhere')"}), 1u);
    }

    TEST_F(PhysicsJoint3DTest, AWorldDroppedWithJointsBuildsThemAgain) {
        ASSERT_NO_FATAL_FAILURE(Load(HangingBob()));
        Step();

        Component<PhysicsWorld3DComponent>("World3D").SetUnitsPerMeter(2.0f);
        EXPECT_FALSE(Physics3D().IsBuilt());
        Step(kStepsPerSecond);

        EXPECT_EQ(Constraints(), 1u);
        // A metre is two units now, so the bob of the scene is half a metre from its pivot
        EXPECT_NEAR((PointOfBody("Bob", {0.0f, 0.5f, 0.0f}) - JPH::Vec3(0.0f, 2.5f, 0.0f)).Length(), 0.0f, kHeld);
    }

    TEST_F(PhysicsJoint3DTest, TwoBodiesThatDoNotTurnAreJoinedWithNoAssertion) {
        constexpr StringView kFixed = R"(fixedRotation="true")";
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}{}{}{}", kWorld3D, BobNode("A", 0.0f, 4.0f, kFixed), BobNode("B", 1.0f, 4.0f, kFixed), BobNode("C", 2.0f, 4.0f, kFixed),
                        WeldNode("Weld", "A", "B", R"(<anchorA x="1" y="0" z="0"/>)"), HingeNode("Hinge", "B", "C", R"(<anchorA x="1" y="0" z="0"/>)"), PivotNode("Unused", 9.0f, 9.0f))));

        Step(kStepsPerSecond);

        EXPECT_EQ(Constraints(), 2u);
        EXPECT_NEAR((PositionOfBody("C") - PositionOfBody("A")).GetX(), 2.0f, kHeld);
    }

}  // namespace BECore::Tests
