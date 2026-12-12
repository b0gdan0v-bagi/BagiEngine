// The joints of a 3D world: what a joint component makes of the bodies it names, and what becomes of it as they come, go and move.

#include <BECore/Logger/LogEvent.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <Common/LogRecorder.h>
#include <Physics/Components/DistanceJointComponent.h>
#include <Physics/Components/PhysicsWorld3DComponent.h>
#include <Physics/Components/PrismaticJointComponent.h>
#include <Physics/Components/RevoluteJointComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/Components/WeldJointComponent.h>
#include <cmath>

namespace BECore::Tests {

    namespace {

        constexpr StringView kStillWorld = R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent"><gravity x="0" y="0" z="0"/></component></components></node>)";

        /// How far a point of a joint may be from where the joint holds it
        constexpr float kHeld = 0.02f;
        /// How near the centres of two balls of the default size come as they rest against each other: their radii, less what Jolt lets them sink
        constexpr float kTouching = 0.47f;
        /// The dot of two turns that are the same, short of 1 by what the solver leaves
        constexpr float kSameTurn = 0.999f;

        constexpr float kHalfTurnSine = 0.70710678f;
        constexpr float kDegrees = 180.0f / JPH::JPH_PI;
        /// How far a resting angle, in degrees, or a resting place may be from a limit or a target
        constexpr float kAngleHeld = 1.0f;

        /// A world with no gravity whose metre is ten units of the scene
        constexpr StringView kTenUnits =
            R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" unitsPerMeter="10"><gravity x="0" y="0" z="0"/></component></components></node>)";

        /// A static body with no collider, which only a joint can name
        String PivotNode(StringView name, float x, float y) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RigidBodyComponent" bodyType="Static"/></components></node>)", name, x,
                          y);
        }

        /// A dynamic ball at (@p x, @p y, 0), with the attributes @p body of its body and the elements @p fields under it
        String BobNode(StringView name, float x, float y, StringView body = {}, StringView fields = {}, StringView rotation = {}, float radius = 0.25f) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}">{}</component><component type="RigidBodyComponent" {}>{}</component>
                <component type="SphereColliderComponent" radius="{}"/></components></node>)",
                          name, x, y, rotation, body, fields, radius);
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

        String SliderNode(StringView name, StringView bodyA, StringView bodyB, StringView attributes, StringView axis) {
            return Format(R"(<node name="{}"><components><component type="PrismaticJointComponent" bodyA="{}" bodyB="{}" {}>{}</component></components></node>)", name, bodyA, bodyB, attributes, axis);
        }

        String DistanceNode(StringView name, StringView bodyA, StringView bodyB, StringView attributes = {}) {
            return Format(R"(<node name="{}"><components><component type="DistanceJointComponent" bodyA="{}" bodyB="{}" {}/></components></node>)", name, bodyA, bodyB, attributes);
        }

        /// A distance joint from a pivot at (@p x, 5, 0) to a ball @p below metres under it
        String Plumb(StringView pivot, StringView bob, StringView joint, float x, float below, StringView attributes) {
            return Format("{}{}{}", PivotNode(pivot, x, 5.0f), BobNode(bob, x, 5.0f - below), DistanceNode(joint, pivot, bob, attributes));
        }

        /// A hinge of @p bob, half a metre along +X of the pivot @p pivot, with the attributes @p attributes and the axis @p axis
        String ArmNode(StringView name, StringView pivot, StringView bob, StringView attributes, StringView axis = R"(<axis x="0" y="0" z="1"/>)") {
            return Format(R"(<node name="{}"><components><component type="RevoluteJointComponent" bodyA="{}" bodyB="{}" {}>{}<anchorB x="-0.5" y="0" z="0"/></component></components></node>)", name,
                          pivot, bob, attributes, axis);
        }

        /**
         * @brief A pivot at (0, @p y, 0) and a ball half a metre along +X of it, as wide as that arm
         *
         * A small ball on a long arm turns far easier than it moves, and the solver then stops short of a limit and falls asleep there
         */
        String Arm(StringView pivot, StringView bob, float y) {
            return Format("{}{}", PivotNode(pivot, 0.0f, y), BobNode(bob, 0.5f, y, {}, {}, {}, 0.5f));
        }

        /// A pivot and a bob on the same place, (@p x, 0, 0), with no collider on the pivot to push the bob off
        String Rail(StringView pivot, StringView bob, float x) {
            return Format("{}{}", PivotNode(pivot, x, 0.0f), BobNode(bob, x, 0.0f));
        }

        /// A pivot at (0, 5, 0) and a ball hanging a metre below it on a hinge, which is at rest from the start
        String HangingBob() {
            return Format("{}{}{}{}", kWorld3D, PivotNode("Pivot", 0.0f, 5.0f), BobNode("Bob", 0.0f, 4.0f), HingeNode("Hinge", "Pivot", "Bob", R"(<anchorB x="0" y="1" z="0"/>)"));
        }

        /// A joint that holds nothing: a spring of 0 hertz and no bound, so all it does is keep its two bodies from colliding
        String LooseNode(StringView name, StringView bodyA, StringView bodyB, StringView attributes = {}) {
            return DistanceNode(name, bodyA, bodyB, Format(R"(enableSpring="true" {})", attributes));
        }

        class PhysicsJoint3DTest : public PhysicsContactScene3DTest {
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

            /// The angle of the arm from (0, @p y, 0) to @p bob in the XY plane, in degrees, right-handed about +Z
            float ArmAngle(StringView bob, float y = 0.0f) const {
                const JPH::Vec3 arm = PositionOfBody(bob) - JPH::Vec3(0.0f, y, 0.0f);
                return std::atan2(arm.GetY(), arm.GetX()) * kDegrees;
            }

            /// Writes the number field @p field of @p component as the inspector does
            template <typename T>
            void Write(T& component, StringView field, double value) const {
                ASSERT_TRUE(SetProperty(TypedRef::Of(component), field, PropertyValue(value), {}).has_value()) << String(field).c_str();
                component.OnPropertyWritten(field);
            }

            template <typename T>
            void WriteFlag(T& component, StringView field, bool value) const {
                ASSERT_TRUE(SetProperty(TypedRef::Of(component), field, PropertyValue(value), {}).has_value()) << String(field).c_str();
                component.OnPropertyWritten(field);
            }

            /// How far @p node is from (@p x, 5, 0), where Plumb() has its pivot
            float Hang(StringView node, float x = 0.0f) const {
                return (PositionOfBody(node) - JPH::Vec3(x, 5.0f, 0.0f)).Length();
            }

            /// How many contacts of @p kind the next @p steps steps report
            size_t CountContacts(PhysicsContactKind kind, int steps) {
                size_t count = 0;
                for (int i = 0; i < steps; ++i) {
                    Step();
                    count += Contacts(kind).size();
                }
                return count;
            }

            /// How far apart the origins of the two bodies are
            float Between(StringView first, StringView second) const {
                return (PositionOfBody(second) - PositionOfBody(first)).Length();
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

    TEST_F(PhysicsJoint3DTest, APositiveMotorSpeedTurnsRightHandedAboutTheAxisAndSlidesAlongIt) {
        constexpr StringView kMotor = R"(enableMotor="true" motorSpeed="1" maxMotorTorque="100")";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kTenUnits, Arm("Pivot", "Bob", 0.0f), ArmNode("Hinge", "Pivot", "Bob", kMotor, R"(<axis x="0" y="1" z="0"/>)"), Rail("Stop", "Car", 30.0f),
                                            SliderNode("Slider", "Stop", "Car", R"(enableMotor="true" motorSpeed="5" maxMotorForce="100")", R"(<axis x="0" y="0.6" z="0.8"/>)"))));

        Step(kStepsPerSecond);

        // A radian about +Y takes +X towards -Z
        const Vec3 bob = Require(Node("Bob").FindTransform()).GetPosition();
        EXPECT_NEAR(bob.x, 0.5f * std::cos(1.0f), 0.05f);
        EXPECT_NEAR(bob.y, 0.0f, 0.05f);
        EXPECT_NEAR(bob.z, -0.5f * std::sin(1.0f), 0.05f);
        // 5 units a second along the axis, from where it was made
        const Vec3 car = Require(Node("Car").FindTransform()).GetPosition();
        EXPECT_NEAR(car.x, 30.0f, 0.05f);
        EXPECT_NEAR(car.y, 3.0f, 0.2f);
        EXPECT_NEAR(car.z, 4.0f, 0.2f);
    }

    TEST_F(PhysicsJoint3DTest, ALimitHoldsASwingAlsoWhereItsRangeDoesNotContainTheZero) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}{}", kWorld3D, Arm("P1", "Above", 0.0f), ArmNode("H1", "P1", "Above", R"(enableLimit="true" lowerAngle="20" upperAngle="40")"),
                                            Arm("P2", "Below", 10.0f), ArmNode("H2", "P2", "Below", R"(enableLimit="true" lowerAngle="-40" upperAngle="-20")"), Arm("P3", "Exact", 20.0f),
                                            ArmNode("H3", "P3", "Exact", R"(enableLimit="true" lowerAngle="30" upperAngle="30")"))));

        Step(3 * kStepsPerSecond);

        // Gravity takes each to the lower end of its range
        EXPECT_NEAR(ArmAngle("Above"), 20.0f, kAngleHeld);
        EXPECT_NEAR(ArmAngle("Below", 10.0f), -40.0f, kAngleHeld);
        EXPECT_NEAR(ArmAngle("Exact", 20.0f), 30.0f, kAngleHeld);
    }

    TEST_F(PhysicsJoint3DTest, ALimitHoldsASlideAlsoWhereItsRangeDoesNotContainTheZero) {
        constexpr StringView kUp = R"(<axis x="0" y="1" z="0"/>)";
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}{}{}{}", kWorld3D, Rail("P1", "Above", 0.0f), SliderNode("S1", "P1", "Above", R"(enableLimit="true" lowerTranslation="1" upperTranslation="2")", kUp),
                        Rail("P2", "Below", 5.0f), SliderNode("S2", "P2", "Below", R"(enableLimit="true" lowerTranslation="-2" upperTranslation="-1")", kUp), Rail("P3", "Exact", 10.0f),
                        SliderNode("S3", "P3", "Exact", R"(enableLimit="true" lowerTranslation="1.5" upperTranslation="1.5")", kUp))));

        Step(3 * kStepsPerSecond);

        EXPECT_NEAR(PositionOfBody("Above").GetY(), 1.0f, kHeld);
        EXPECT_NEAR(PositionOfBody("Below").GetY(), -2.0f, kHeld);
        EXPECT_NEAR(PositionOfBody("Exact").GetY(), 1.5f, kHeld);
    }

    TEST_F(PhysicsJoint3DTest, ASpringPullsToItsTargetWithinTheLimitAndAt0HertzPullsNothing) {
        constexpr StringView kSpring = R"(enableSpring="true" springHertz="2" springDampingRatio="1" targetAngle="45")";
        constexpr StringView kAlongX = R"(<axis x="1" y="0" z="0"/>)";
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}{}{}{}{}{}{}{}{}{}", kStillWorld, Arm("P1", "Free", 0.0f), ArmNode("H1", "P1", "Free", kSpring), Arm("P2", "Stopped", 10.0f),
                        ArmNode("H2", "P2", "Stopped", Format("{} enableLimit=\"true\" lowerAngle=\"-10\" upperAngle=\"30\"", kSpring)), Arm("P3", "Shifted", 20.0f),
                        ArmNode("H3", "P3", "Shifted", R"(enableSpring="true" springHertz="2" springDampingRatio="1" targetAngle="30" enableLimit="true" lowerAngle="20" upperAngle="40")"),
                        Arm("P4", "Loose", 30.0f), ArmNode("H4", "P4", "Loose", R"(enableSpring="true" springHertz="0" targetAngle="45")"), Rail("P5", "Car", 40.0f),
                        SliderNode("S1", "P5", "Car", R"(enableSpring="true" springHertz="2" springDampingRatio="1" targetTranslation="1.5")", kAlongX), Rail("P6", "Bounded", 50.0f),
                        SliderNode("S2", "P6", "Bounded",
                                   R"(enableSpring="true" springHertz="2" springDampingRatio="1" targetTranslation="1.5" enableLimit="true" lowerTranslation="1" upperTranslation="2")", kAlongX))));

        Step(4 * kStepsPerSecond);

        EXPECT_NEAR(ArmAngle("Free"), 45.0f, kAngleHeld);
        EXPECT_NEAR(ArmAngle("Stopped", 10.0f), 30.0f, kAngleHeld);
        EXPECT_NEAR(ArmAngle("Shifted", 20.0f), 30.0f, kAngleHeld);
        EXPECT_NEAR(ArmAngle("Loose", 30.0f), 0.0f, kAngleHeld);
        EXPECT_NEAR(PositionOfBody("Car").GetX(), 41.5f, kHeld);
        EXPECT_NEAR(PositionOfBody("Bounded").GetX(), 51.5f, kHeld);
    }

    TEST_F(PhysicsJoint3DTest, ASliderKeepsTheOtherBodyOnItsAxisAndUnturned) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}", kWorld3D, PivotNode("Pivot", 0.0f, 5.0f), BobNode("Car", 0.0f, 5.0f, {}, R"(<linearVelocity x="1" y="2" z="3"/><angularVelocity x="1" y="2" z="3"/>)"),
                        SliderNode("Slider", "Pivot", "Car", {}, R"(<axis x="1" y="0" z="0"/>)"))));

        Step(kStepsPerSecond);

        EXPECT_GT(PositionOfBody("Car").GetX(), 0.5f);
        EXPECT_NEAR(PositionOfBody("Car").GetY(), 5.0f, kHeld);
        EXPECT_NEAR(PositionOfBody("Car").GetZ(), 0.0f, kHeld);
        EXPECT_GT(std::abs(TurnOfBody("Car").Dot(JPH::Quat::sIdentity())), kSameTurn);
    }

    TEST_F(PhysicsJoint3DTest, ALimitWrittenByItsFieldAppliesAndTheZeroStays) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kStillWorld, Arm("Pivot", "Bob", 0.0f),
                                            ArmNode("Hinge", "Pivot", "Bob", R"(enableLimit="true" lowerAngle="-10" upperAngle="30" enableMotor="true" motorSpeed="2" maxMotorTorque="100")"))));
        Step(kStepsPerSecond);
        ASSERT_NEAR(ArmAngle("Bob"), 30.0f, kAngleHeld);

        ASSERT_NO_FATAL_FAILURE(Write(Component<RevoluteJointComponent>("Hinge"), "upperAngle", 60.0));
        Step(kStepsPerSecond);

        EXPECT_NEAR(ArmAngle("Bob"), 60.0f, kAngleHeld);
        EXPECT_EQ(Constraints(), 1u);
    }

    TEST_F(PhysicsJoint3DTest, AMotorStartedByItsSetterTurnsASleepingPair) {
        constexpr StringView kWithTorque =
            R"(<node name="Hinge"><components><component type="RevoluteJointComponent" bodyA="Pivot" bodyB="Bob" maxMotorTorque="100"><anchorB x="0" y="1" z="0"/></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, PivotNode("Pivot", 0.0f, 5.0f), BobNode("Bob", 0.0f, 4.0f), kWithTorque)));
        Step(2 * kStepsPerSecond);
        ASSERT_FALSE(IsAwake("Bob"));

        RevoluteJointComponent& hinge = Component<RevoluteJointComponent>("Hinge");
        hinge.SetMotorSpeed(1.0f);
        hinge.SetMotorEnabled(true);
        Step(kStepsPerSecond);

        // A radian about +Z from hanging down
        EXPECT_NEAR(PositionOfBody("Bob").GetX(), std::sin(1.0f), 0.05f);
    }

    TEST_F(PhysicsJoint3DTest, WithTheMotorAndTheSpringBothEnabledTheMotorDrivesAndItIsSaidOnce) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kStillWorld, Arm("Pivot", "Bob", 0.0f),
                                            ArmNode("Hinge", "Pivot", "Bob", R"(enableMotor="true" motorSpeed="1" maxMotorTorque="100" enableSpring="true" springHertz="5" targetAngle="-45")"))));
        LogRecorder log;

        for (int i = 0; i < kStepsPerSecond; ++i) {
            Component<RevoluteJointComponent>("Hinge").SetMotorSpeed(1.0f);
            Step();
        }
        LogEvent::Flush();

        EXPECT_NEAR(ArmAngle("Bob"), kDegrees, kAngleHeld);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Hinge", "the spring is ignored"}), 1u);
    }

    TEST_F(PhysicsJoint3DTest, ARodKeepsTheLengthItWasMadeAtAndTheOneWritten) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, PivotNode("Pivot", 0.0f, 5.0f), BobNode("Bob", 1.0f, 5.0f),
                                            DistanceNode("Rod", "Pivot", "Bob", R"(enableLimit="true" maxLength="3" enableMotor="true" motorSpeed="1" maxMotorForce="100")"))));
        float lowest = 5.0f;
        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            Step();
            ASSERT_NEAR(Hang("Bob"), 1.0f, kHeld) << "step " << i;
            lowest = eastl::min(lowest, PositionOfBody("Bob").GetY());
        }
        EXPECT_LT(lowest, 4.2f);
        EXPECT_EQ(Constraints(), 1u);

        Component<DistanceJointComponent>("Rod").SetLength(2.0f);
        Step(kStepsPerSecond);

        EXPECT_NEAR(Hang("Bob"), 2.0f, kHeld);
    }

    TEST_F(PhysicsJoint3DTest, ASpringOfADistanceJointStretchesAndComesBackAsItIsStiffened) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, Plumb("Pivot", "Bob", "Spring", 0.0f, 1.0f, R"(enableSpring="true" springHertz="1" springDampingRatio="1")"))));
        DistanceJointComponent& spring = Component<DistanceJointComponent>("Spring");

        Step(4 * kStepsPerSecond);
        // A spring of f hertz under gravity g stretches by g / (2 pi f)^2
        EXPECT_NEAR(Hang("Bob"), 1.25f, 0.05f);

        ASSERT_NO_FATAL_FAILURE(Write(spring, "springHertz", 4.0));
        Step(2 * kStepsPerSecond);
        EXPECT_NEAR(Hang("Bob"), 1.0f, 0.03f);

        ASSERT_NO_FATAL_FAILURE(WriteFlag(spring, "enableSpring", false));
        Step(kStepsPerSecond);
        EXPECT_NEAR(Hang("Bob"), 1.0f, 0.005f);
        EXPECT_EQ(Constraints(), 1u);
    }

    TEST_F(PhysicsJoint3DTest, ARopeGoesNoFartherThanItsLongestAndPullsNothingWithin) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, Plumb("Pivot", "Bob", "Rope", 0.0f, 1.0f, R"(enableSpring="true" enableLimit="true" maxLength="2")"))));

        Step(kStepsPerSecond / 4);
        // Falling free
        EXPECT_NEAR(PositionOfBody("Bob").GetY(), 3.68f, 0.05f);

        for (int i = 0; i < 3 * kStepsPerSecond; ++i) {
            Step();
            ASSERT_LT(Hang("Bob"), 2.1f) << "step " << i;
        }
        EXPECT_NEAR(Hang("Bob"), 2.0f, kHeld);
        EXPECT_EQ(Constraints(), 1u);
    }

    TEST_F(PhysicsJoint3DTest, AMotorOfADistanceJointWindsAtItsSpeedWithNoMoreThanItsForceAndNotPastTheLimit) {
        constexpr StringView kSpring = R"(enableSpring="true" enableMotor="true")";
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}{}", kWorld3D, Plumb("P1", "Out", "D1", 0.0f, 1.0f, Format(R"({} motorSpeed="0.5" maxMotorForce="100")", kSpring)),
                        Plumb("P2", "Up", "D2", 5.0f, 2.0f, Format(R"({} motorSpeed="-0.5" maxMotorForce="100")", kSpring)),
                        Plumb("P3", "Weak", "D3", 10.0f, 1.0f, Format(R"({} motorSpeed="-0.5" maxMotorForce="0.1")", kSpring)),
                        Plumb("P4", "Capped", "D4", 15.0f, 1.0f, Format(R"({} motorSpeed="0.5" maxMotorForce="100" springHertz="1" enableLimit="true" maxLength="1.2")", kSpring)))));

        Step(kStepsPerSecond);

        EXPECT_NEAR(Hang("Out"), 1.5f, kHeld);
        EXPECT_NEAR(Hang("Up", 5.0f), 1.5f, kHeld);
        // The ball weighs more than the motor has, so it falls
        EXPECT_GT(Hang("Weak", 10.0f), 2.0f);
        EXPECT_NEAR(Hang("Capped", 15.0f), 1.2f, kHeld);
        // A motor alone for each of the first three, and a spring, a limit and a motor for the last
        EXPECT_EQ(Constraints(), 6u);

        Component<DistanceJointComponent>("D1").SetMotorSpeed(-0.5f);
        Step(kStepsPerSecond);
        EXPECT_NEAR(Hang("Out"), 1.0f, kHeld);
    }

    TEST_F(PhysicsJoint3DTest, AWrittenLengthMovesASleepingPair) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, Plumb("Pivot", "Bob", "Rod", 0.0f, 1.0f, {}))));
        Step(2 * kStepsPerSecond);
        ASSERT_FALSE(IsAwake("Bob"));

        Component<DistanceJointComponent>("Rod").SetLength(2.0f);
        EXPECT_FALSE(IsAwake("Bob"));
        Step(kStepsPerSecond);

        EXPECT_NEAR(PositionOfBody("Bob").GetY(), 3.0f, kHeld);
    }

    TEST_F(PhysicsJoint3DTest, ASoftWeldSagsAndASoftnessWrittenBackTo0MakesItRigid) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}", kWorld3D, PivotNode("P1", 0.0f, 10.0f), BobNode("Hung", 1.0f, 10.0f), WeldNode("Linear", "P1", "Hung", R"(<anchorA x="1" y="0" z="0"/>)"),
                                            Arm("P2", "Bent", 0.0f), WeldNode("Angular", "P2", "Bent", R"(<anchorB x="-0.5" y="0" z="0"/>)"))));
        WeldJointComponent& linear = Component<WeldJointComponent>("Linear");
        WeldJointComponent& angular = Component<WeldJointComponent>("Angular");
        ASSERT_NO_FATAL_FAILURE(Write(linear, "linearHertz", 1.0));
        ASSERT_NO_FATAL_FAILURE(Write(linear, "linearDampingRatio", 1.0));
        ASSERT_NO_FATAL_FAILURE(Write(angular, "angularHertz", 3.0));
        ASSERT_NO_FATAL_FAILURE(Write(angular, "angularDampingRatio", 1.0));

        Step(4 * kStepsPerSecond);

        // The soft place gives way and the turn stays
        EXPECT_NEAR(PositionOfBody("Hung").GetY(), 9.75f, 0.05f);
        EXPECT_GT(std::abs(TurnOfBody("Hung").Dot(JPH::Quat::sIdentity())), kSameTurn);
        // The soft turn gives way and the place stays
        EXPECT_LT(ArmAngle("Bent"), -3.0f);
        EXPECT_GT(ArmAngle("Bent"), -45.0f);
        EXPECT_NEAR((PointOfBody("Bent", {-0.5f, 0.0f, 0.0f})).Length(), 0.0f, kHeld);

        ASSERT_NO_FATAL_FAILURE(Write(linear, "linearHertz", 0.0));
        ASSERT_NO_FATAL_FAILURE(Write(angular, "angularHertz", 0.0));
        Step(2 * kStepsPerSecond);

        EXPECT_NEAR(PositionOfBody("Hung").GetY(), 10.0f, kHeld);
        EXPECT_NEAR(ArmAngle("Bent"), 0.0f, kAngleHeld);
        EXPECT_EQ(Constraints(), 2u);
    }

    TEST_F(PhysicsJoint3DTest, ASoftWeldAuthoredTurnedStaysAtRestWithoutGravity) {
        const String turned = Format(R"(<rotation x="0" y="0" z="{}" w="{}"/>)", kHalfTurnSine, kHalfTurnSine);
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kStillWorld, BobNode("A", 0.0f, 0.0f), BobNode("B", 1.0f, 0.0f, {}, {}, turned),
                                            WeldNode("Weld", "A", "B", R"(<anchorA x="0.5" y="0" z="0"/><anchorB x="0" y="0.5" z="0"/>)"))));
        WeldJointComponent& weld = Component<WeldJointComponent>("Weld");
        ASSERT_NO_FATAL_FAILURE(Write(weld, "linearHertz", 5.0));
        ASSERT_NO_FATAL_FAILURE(Write(weld, "angularHertz", 5.0));

        Step(kStepsPerSecond);

        EXPECT_NEAR((PositionOfBody("A") - JPH::Vec3::sZero()).Length(), 0.0f, kHeld);
        EXPECT_NEAR((PositionOfBody("B") - JPH::Vec3(1.0f, 0.0f, 0.0f)).Length(), 0.0f, kHeld);
        EXPECT_GT(std::abs(Against("A", "B").Dot(JPH::Quat(0.0f, 0.0f, kHalfTurnSine, kHalfTurnSine))), kSameTurn);
        EXPECT_EQ(Constraints(), 1u);
    }

    TEST_F(PhysicsJoint3DTest, JoinedBodiesPassThroughEachOtherUntilTheJointIsRemovedOrLetsThemCollide) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}{}", kStillWorld, BobNode("A", 0.0f, 0.0f), BobNode("B", 0.3f, 0.0f), LooseNode("Removed", "A", "B"), BobNode("C", 5.0f, 0.0f),
                                            BobNode("D", 5.3f, 0.0f), LooseNode("Written", "C", "D"))));
        EXPECT_EQ(CountContacts(PhysicsContactKind::BeginTouch, kStepsPerSecond), 0u);
        EXPECT_NEAR(Between("A", "B"), 0.3f, kHeld);
        EXPECT_NEAR(Between("C", "D"), 0.3f, kHeld);

        Remove("Removed");
        EXPECT_EQ(CountContacts(PhysicsContactKind::BeginTouch, kStepsPerSecond), 1u);
        EXPECT_GT(Between("A", "B"), kTouching);
        EXPECT_NEAR(Between("C", "D"), 0.3f, kHeld);

        ASSERT_NO_FATAL_FAILURE(WriteFlag(Component<DistanceJointComponent>("Written"), "collideConnected", true));
        EXPECT_EQ(CountContacts(PhysicsContactKind::BeginTouch, kStepsPerSecond), 1u);
        EXPECT_GT(Between("C", "D"), kTouching);
    }

    TEST_F(PhysicsJoint3DTest, AJointMadeBetweenTouchingBodiesEndsTheirTouchAndRemovingItBeginsItAnew) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, ContactFloor3D(), BobNode("Bob", 0.0f, 0.25f))));
        ASSERT_EQ(CountContacts(PhysicsContactKind::BeginTouch, 2 * kStepsPerSecond), 1u);
        ASSERT_FALSE(IsAwake("Bob"));

        Insert(LooseNode("Loose", "Floor", "Bob"));
        EXPECT_EQ(CountContacts(PhysicsContactKind::EndTouch, 3), 1u);

        Remove("Loose");
        EXPECT_EQ(CountContacts(PhysicsContactKind::BeginTouch, 3), 1u);

        Insert(LooseNode("Loose", "Floor", "Bob"));
        Step(kStepsPerSecond);
        EXPECT_LT(PositionOfBody("Bob").GetY(), -1.0f);
    }

    TEST_F(PhysicsJoint3DTest, AThirdBodyStillCollidesWithBothOfAJoinedPairAndOneJointThatKeepsThemApartIsEnough) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}{}{}", kStillWorld, BobNode("A", 0.0f, 0.0f), BobNode("B", 0.3f, 0.0f), LooseNode("Apart", "A", "B"),
                                            LooseNode("Colliding", "A", "B", R"(collideConnected="true")"), BobNode("C", 0.15f, 0.3f), BobNode("D", 5.0f, 0.0f), LooseNode("Elsewhere", "C", "D"))));

        Step(2 * kStepsPerSecond);

        EXPECT_GT(Between("C", "A"), kTouching);
        EXPECT_GT(Between("C", "B"), kTouching);
        EXPECT_LT(Between("A", "B"), kTouching);
    }

    TEST_F(PhysicsJoint3DTest, ContentValidateListsWhatAThreeDimensionalWorldCannotMakeOfAJoint) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}{}{}", kWorld3D, PivotNode("Pivot", 0.0f, 5.0f), BobNode("Bob", 0.0f, 4.0f), HingeNode("Good", "Pivot", "Bob", R"(<axis x="1" y="0" z="0"/>)"),
                                            HingeNode("Flat", "Pivot", "Bob", R"(<axis x="0" y="0" z="0"/>)"), HingeNode("Far", "Pivot", "Bob", R"(<anchorA x="0" y="0" z="1e30"/>)"),
                                            ArmNode("Both", "Pivot", "Bob", R"(enableMotor="true" enableSpring="true")"),
                                            SliderNode("Wild", "Pivot", "Bob", R"(lowerTranslation="2" upperTranslation="1" maxMotorForce="-1")", R"(<axis x="0" y="0" z="1"/>)"))));

        const ContentFindings findings = Validate();

        const auto errors = [&findings](StringView node, StringView field, StringView part) { return CountFindings(findings, ContentSeverity::Error, node, field, part); };
        EXPECT_EQ(errors("Flat", "axis", "no joint"), 1u);
        EXPECT_EQ(errors("Far", "anchorA", "not a place"), 1u);
        EXPECT_EQ(errors("Wild", "upperTranslation", "the other way round"), 1u);
        EXPECT_EQ(errors("Wild", "maxMotorForce", "outside"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Both", "enableSpring", "one motor"), 1u);
        for (const ContentFinding& finding : findings.GetKept()) {
            EXPECT_FALSE(finding.node == "Good") << finding.message.c_str();
        }
    }

    TEST_F(PhysicsJoint3DTest, ContentValidateOfASceneWithNoWorldReportsOnlyAnAxisThatBothWorldsRefuse) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", PivotNode("Pivot", 0.0f, 5.0f), BobNode("Bob", 0.0f, 4.0f), HingeNode("AlongX", "Pivot", "Bob", R"(<axis x="1" y="0" z="0"/>)"),
                                            HingeNode("Flat", "Pivot", "Bob", R"(<axis x="0" y="0" z="0"/>)"), ArmNode("Both", "Pivot", "Bob", R"(enableMotor="true" enableSpring="true")"))));

        const ContentFindings findings = Validate();

        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "AlongX", "axis", "no joint"), 0u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Flat", "axis", "no joint"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Both", "enableSpring", "one motor"), 0u);
    }

}  // namespace BECore::Tests
