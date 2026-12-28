// The joints of a physics world: what a joint component makes of the bodies it names, and when there is none.

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneControl.h>
#include <Common/ControlTestSupport.h>
#include <Common/LogRecorder.h>
#include <Physics/Components/DistanceJointComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/PrismaticJointComponent.h>
#include <Physics/Components/RevoluteJointComponent.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <box2d/box2d.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kArm = 100.0f;
        constexpr float kHalfBody = 20.0f;
        constexpr float kAngleTolerance = 0.03f;

        constexpr StringView kWeightless = R"(<node name="World"><components><component type="PhysicsWorld2DComponent"><gravity x="0" y="0"/></component></components></node>)";

        /// The anchor of a bob that stands an arm to the right of its pivot
        constexpr StringView kAtPivot = R"(<anchorB x="-100" y="0"/>)";

        /// A static body without a shape whose box is centred on (@p x, @p y)
        String PivotNode(StringView name, float x, float y) {
            return BallNode(name, x - kHalfBody, y - kHalfBody, R"(bodyType="Static")", {});
        }

        /// A round dynamic body whose box is centred on (@p x, @p y)
        String BobNode(StringView name, float x, float y) {
            return BallNode(name, x - kHalfBody, y - kHalfBody);
        }

        String JointNode(StringView type, StringView name, StringView bodyA, StringView bodyB, StringView attributes = {}, StringView children = {}) {
            return Format(R"(<node name="{}"><components><component type="{}" bodyA="{}" bodyB="{}" {}>{}</component></components></node>)", name, type, bodyA, bodyB, attributes, children);
        }

        String HingeNode(StringView name, StringView bodyA, StringView bodyB, StringView attributes = {}, StringView children = kAtPivot) {
            return JointNode("RevoluteJointComponent", name, bodyA, bodyB, attributes, children);
        }

        constexpr StringView kAlongX = R"(<axis x="1"/>)";

        String SliderNode(StringView name, StringView bodyA, StringView bodyB, StringView attributes = {}, StringView children = kAlongX) {
            return JointNode("PrismaticJointComponent", name, bodyA, bodyB, attributes, children);
        }

        String RodNode(StringView name, StringView bodyA, StringView bodyB, StringView attributes = {}) {
            return JointNode("DistanceJointComponent", name, bodyA, bodyB, attributes);
        }

        /// A pivot at (400, 200) and a bob an arm to the right of it
        String Pendulum() {
            return Format("{}{}", PivotNode("Pivot", 400.0f, 200.0f), BobNode("Bob", 400.0f + kArm, 200.0f));
        }

        class PhysicsJointTest : public PhysicsSceneTest {
        protected:
            void TearDown() override {
                CoreManager::GetSceneEditHistory().Clear();
                PhysicsSceneTest::TearDown();
            }

            /// The joint of @p node, or a failure of the case and a null id, which only b2Joint_IsValid() may be asked about
            b2JointId JointOf(StringView node) const {
                const SceneNode& holder = Node(node);
                for (const PhysicsJointRecord& record : Physics().GetState().joints.GetAll()) {
                    if (record.component != nullptr && &record.component->GetNode() == &holder && b2Joint_IsValid(record.joint)) {
                        return record.joint;
                    }
                }
                ADD_FAILURE() << "no joint of " << node.data();
                return b2_nullJointId;
            }

            /// Whether the body B of the joint of @p node is the body of @p body
            bool JoinsAsB(StringView node, StringView body) const {
                const b2JointId joint = JointOf(node);
                return b2Joint_IsValid(joint) && B2_ID_EQUALS(b2Joint_GetBodyB(joint), BodyOf(body));
            }

            b2BodyId BodyOf(StringView node) const {
                const SceneNode& holder = Node(node);
                for (const PhysicsBodyRecord& record : Physics().GetState().bodies.GetAll()) {
                    if (record.component != nullptr && &record.component->GetNode() == &holder) {
                        return record.body;
                    }
                }
                return b2_nullBodyId;
            }

            /// `scene_set` of the field @p field of the joint of @p node to the JSON @p value
            void Write(StringView node, StringView field, StringView value, StringView component = "RevoluteJointComponent") {
                ControlService service;
                RegisterSceneControl(service, [this] { return &Main(); });
                const String params = Format(R"({{"node":"{}","component":"{}","path":"{}","value":{}}})", node, component, field, value);
                const ControlReply written = CallControlText(service, 1, "scene_set", params);
                ASSERT_TRUE(written.IsOk()) << written.ErrorMessage().c_str();
            }

            float AngleOf(StringView node) const {
                const b2JointId joint = JointOf(node);
                return b2Joint_IsValid(joint) ? b2RevoluteJoint_GetCurrentAngle(joint) : 0.0f;
            }

            /// Where the centre of the box of @p node is, from (@p x, @p y)
            Vec2 CentreFrom(StringView node, float x, float y) const {
                const Vec2 corner = PositionOf(node);
                return {corner.x + kHalfBody - x, corner.y + kHalfBody - y};
            }

            /// How far the centre of the box of @p node is from (@p x, @p y)
            float DistanceFrom(StringView node, float x, float y) const {
                const Vec2 apart = CentreFrom(node, x, y);
                return std::hypot(apart.x, apart.y);
            }
        };

    }  // namespace

    TEST_F(PhysicsJointTest, ABobOnAHingeKeepsItsDistanceToThePivot) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, Pendulum(), HingeNode("Hinge", "Pivot", "Bob"))));

        float lowest = 0.0f;
        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            Step();
            const Vec2 arm = CentreFrom("Bob", 400.0f, 200.0f);
            ASSERT_NEAR(std::hypot(arm.x, arm.y), kArm, 2.0f) << "step " << i;
            lowest = eastl::max(lowest, arm.y);
        }

        EXPECT_GT(lowest, 0.9f * kArm);
        EXPECT_EQ(Counters().jointCount, 1);
    }

    TEST_F(PhysicsJointTest, ALimitHoldsTheSwingAndAnAxisAgainstZMirrorsIt) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}{}{}", kWorld, Pendulum(), HingeNode("Hinge", "Pivot", "Bob", R"(enableLimit="true" lowerAngle="-10" upperAngle="30")"), PivotNode("Mirror", 900.0f, 200.0f),
                        BobNode("Other", 900.0f + kArm, 200.0f),
                        HingeNode("Mirrored", "Mirror", "Other", R"(enableLimit="true" lowerAngle="-30" upperAngle="10")", R"(<axis x="0" y="0" z="-1"/><anchorB x="-100" y="0"/>)"))));

        Step(3 * kStepsPerSecond);

        // 30 degrees below the horizontal, on screen
        const Vec2 arm = CentreFrom("Bob", 400.0f, 200.0f);
        EXPECT_NEAR(arm.x, 86.6f, 2.0f);
        EXPECT_NEAR(arm.y, 50.0f, 2.0f);
        const Vec2 mirrored = CentreFrom("Other", 900.0f, 200.0f);
        EXPECT_NEAR(mirrored.x, arm.x, 0.5f);
        EXPECT_NEAR(mirrored.y, arm.y, 0.5f);
    }

    TEST_F(PhysicsJointTest, TheMotorAndTheSpringOfAHingeTurnItTheWayOfItsAxis) {
        constexpr StringView kAgainstZ = R"(<axis x="0" y="0" z="-1"/><anchorB x="-100" y="0"/>)";
        ASSERT_NO_FATAL_FAILURE(Load(
            Format("{}{}{}{}{}{}", kWeightless, Pendulum(), HingeNode("Motor", "Pivot", "Bob", R"(enableMotor="true" motorSpeed="1" maxMotorTorque="1000")", kAgainstZ),
                   PivotNode("Mirror", 900.0f, 200.0f), BobNode("Other", 900.0f + kArm, 200.0f),
                   // About the bob's own centre: Box2D tunes a hinge's spring to the turning of the two bodies, not to what hangs on an arm
                   HingeNode("Spring", "Mirror", "Other", R"(enableSpring="true" springHertz="2" springDampingRatio="1" targetAngle="45")", R"(<axis x="0" y="0" z="-1"/><anchorA x="100" y="0"/>)"))));

        Step(kStepsPerSecond);
        EXPECT_NEAR(AngleOf("Motor"), -1.0f, kAngleTolerance);

        Step(2 * kStepsPerSecond);
        EXPECT_NEAR(AngleOf("Spring"), -0.25f * B2_PI, kAngleTolerance);
    }

    TEST_F(PhysicsJointTest, BodiesTurnedAgainstEachOtherStartAtAngleZeroAndStayAsTheyAre) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}", kWeightless, Pendulum(), HingeNode("Hinge", "Pivot", "Bob", R"(enableLimit="true" lowerAngle="-10" upperAngle="10")", R"(<anchorB x="0" y="100"/>)"))));
        TransformComponent& bob = Require(Node("Bob").FindTransform());
        bob.SetRotationDegrees(90.0f);
        const Vec2 placed = bob.GetPosition2D();

        Step(kStepsPerSecond);

        EXPECT_NEAR(AngleOf("Hinge"), 0.0f, kAngleTolerance);
        EXPECT_NEAR(bob.GetPosition2D().x, placed.x, 0.5f);
        EXPECT_NEAR(bob.GetPosition2D().y, placed.y, 0.5f);
    }

    TEST_F(PhysicsJointTest, AJointGoesWithItsBodyAndComesBackWithOneOfTheSameName) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, Pendulum(), HingeNode("Hinge", "Pivot", "Bob"))));
        Step();
        ASSERT_EQ(Counters().jointCount, 1);
        LogRecorder log;

        Main().GetRootNode().RemoveChild(&Node("Bob"));
        Step(3);
        LogEvent::Flush();
        EXPECT_EQ(Counters().jointCount, 0);
        EXPECT_EQ(log.Count(LogLevel::Error, {"'Hinge'", "'bodyB' names no node"}), 1u);

        Insert(BobNode("Bob", 400.0f + kArm, 200.0f));
        Step();
        EXPECT_EQ(Counters().jointCount, 1);
    }

    TEST_F(PhysicsJointTest, ATargetThatIsNoBodyGivesNoJointAndOneError) {
        constexpr StringView kPlain = R"(<node name="Plain"><components><component type="TransformComponent"/></components></node>)";
        constexpr StringView kRefused = R"(<node name="Refused"><components><component type="RigidBodyComponent"/></components></node>)";
        LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}{}{}{}{}{}{}{}{}", kWorld, Pendulum(), kPlain, kRefused, HingeNode("Gone", "Pivot", "Nowhere"), HingeNode("Bare", "Plain", "Bob"), HingeNode("Twice", "Bob", "Bob"),
                        HingeNode("Unnamed", "", "Bob"), HingeNode("Silent", "Pivot", "Refused"), HingeNode("Far", "Pivot", "Bob", {}, R"(<anchorB x="1e30" y="0"/>)"),
                        HingeNode("Flat", "Pivot", "Bob", {}, R"(<axis x="1" y="0"/>)"), HingeNode("Broken", "Pivot", "Bob[x]"))));

        Step(3);
        LogEvent::Flush();

        EXPECT_EQ(Counters().jointCount, 0);
        const auto errorsOf = [&log](StringView node, StringView part) { return log.Count(LogLevel::Error, {"RevoluteJointComponent", node, part}); };
        EXPECT_EQ(errorsOf("'Gone'", "'bodyB' names no node"), 1u);
        EXPECT_EQ(errorsOf("'Bare'", "holds no RigidBodyComponent"), 1u);
        EXPECT_EQ(errorsOf("'Twice'", "the same body"), 1u);
        EXPECT_EQ(errorsOf("'Unnamed'", "'bodyA' is empty"), 1u);
        EXPECT_EQ(errorsOf("'Far'", "'anchorB'"), 1u);
        EXPECT_EQ(errorsOf("'Flat'", "'axis'"), 1u);
        EXPECT_EQ(errorsOf("'Broken'", "'bodyB' names no node"), 1u);
        // What keeps a body out of the world is said of the body alone
        EXPECT_EQ(errorsOf("'Silent'", ""), 0u);

        RevoluteJointComponent& joint = Component<RevoluteJointComponent>("Gone");
        joint.SetBodies("Pivot", "Bob");
        joint.SetAnchors({}, {-kArm, 0.0f, 0.0f});
        Step();
        EXPECT_EQ(Counters().jointCount, 1);

        joint.SetBodies("Pivot", "Nowhere");
        Step(3);
        LogEvent::Flush();
        EXPECT_EQ(Counters().jointCount, 0);
        EXPECT_EQ(errorsOf("'Gone'", "'bodyB' names no node"), 2u);
    }

    TEST_F(PhysicsJointTest, NumbersOutOfRangeAreTakenWithinItAndSaidOnce) {
        LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}", kWeightless, Pendulum(),
                        HingeNode("Hinge", "Pivot", "Bob", R"(enableLimit="true" lowerAngle="500" upperAngle="-500" maxMotorTorque="-1" enableSpring="true" springHertz="-3" targetAngle="900")"))));

        Step(3);
        LogEvent::Flush();

        ASSERT_EQ(Counters().jointCount, 1);
        const b2JointId hinge = JointOf("Hinge");
        ASSERT_TRUE(b2Joint_IsValid(hinge));
        EXPECT_NEAR(b2RevoluteJoint_GetLowerLimit(hinge), -178.0f * B2_PI / 180.0f, kAngleTolerance);
        EXPECT_NEAR(b2RevoluteJoint_GetUpperLimit(hinge), 178.0f * B2_PI / 180.0f, kAngleTolerance);
        for (const StringView field : {"'lowerAngle'", "'upperAngle'", "'maxMotorTorque'", "'springHertz'", "'targetAngle'"}) {
            EXPECT_GE(log.Count(LogLevel::Error, {"'Hinge'", field}), 1u) << field.data();
        }
        EXPECT_EQ(log.Count(LogLevel::Error, {"'Hinge'", "'maxMotorTorque'"}), 1u);
    }

    TEST_F(PhysicsJointTest, ARemovedJointLetsOverlappingBodiesPushApart) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}", kWeightless, BobNode("Left", 400.0f, 200.0f), BobNode("Right", 420.0f, 200.0f), HingeNode("Hinge", "Left", "Right", {}, R"(<anchorA x="20" y="0"/>)"))));
        Step(2 * kStepsPerSecond);
        ASSERT_NEAR(PositionOf("Right").x - PositionOf("Left").x, kHalfBody, 0.5f);
        ASSERT_FALSE(Component<RigidBodyComponent>("Left").IsAwake());

        Node("Hinge").RemoveComponent("RevoluteJointComponent"_intern);
        Step(kStepsPerSecond);

        EXPECT_EQ(Counters().jointCount, 0);
        EXPECT_GT(PositionOf("Right").x - PositionOf("Left").x, 2.0f * kHalfBody - kRestTolerance);
    }

    TEST_F(PhysicsJointTest, AMotorStartedByCodeTurnsASleepingPair) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWeightless, Pendulum(), HingeNode("Hinge", "Pivot", "Bob", R"(maxMotorTorque="1000")"))));
        Step(2 * kStepsPerSecond);
        ASSERT_FALSE(Component<RigidBodyComponent>("Bob").IsAwake());

        RevoluteJointComponent& hinge = Component<RevoluteJointComponent>("Hinge");
        hinge.SetMotorSpeed(1.0f);
        hinge.SetMotorEnabled(true);
        Step(kStepsPerSecond);

        EXPECT_NEAR(AngleOf("Hinge"), 1.0f, kAngleTolerance);
    }

    TEST_F(PhysicsJointTest, AFieldWrittenByNameReachesTheJointWhichKeepsItsZero) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, Pendulum(), HingeNode("Hinge", "Pivot", "Bob"))));
        Step(kStepsPerSecond / 2);
        const b2JointId made = JointOf("Hinge");
        ASSERT_TRUE(b2Joint_IsValid(made));

        ASSERT_NO_FATAL_FAILURE(Write("Hinge", "upperAngle", "30"));
        ASSERT_NO_FATAL_FAILURE(Write("Hinge", "enableLimit", "true"));
        Step(3 * kStepsPerSecond);

        EXPECT_TRUE(B2_ID_EQUALS(JointOf("Hinge"), made));
        const Vec2 arm = CentreFrom("Bob", 400.0f, 200.0f);
        EXPECT_NEAR(arm.x, 86.6f, 2.0f);
        EXPECT_NEAR(arm.y, 50.0f, 2.0f);
    }

    TEST_F(PhysicsJointTest, ASleepingBobFollowsItsMovedPivotAndItsAnchor) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}", kWorld, PivotNode("Pivot", 400.0f, 200.0f), BobNode("Bob", 400.0f, 200.0f + kArm), HingeNode("Hinge", "Pivot", "Bob", {}, R"(<anchorB x="0" y="-100"/>)"))));
        Step(2 * kStepsPerSecond);
        ASSERT_FALSE(Component<RigidBodyComponent>("Bob").IsAwake());

        Require(Node("Pivot").FindTransform()).SetPosition2D({400.0f - kHalfBody, 150.0f - kHalfBody});
        Step(5 * kStepsPerSecond);
        EXPECT_NEAR(CentreFrom("Bob", 400.0f, 150.0f).y, kArm, 2.0f);
        ASSERT_FALSE(Component<RigidBodyComponent>("Bob").IsAwake());

        Component<RevoluteJointComponent>("Hinge").SetAnchors({}, {0.0f, -60.0f, 0.0f});
        Step(5 * kStepsPerSecond);
        EXPECT_NEAR(CentreFrom("Bob", 400.0f, 150.0f).y, 60.0f, 2.0f);
    }

    TEST_F(PhysicsJointTest, ARewrittenPathJoinsTheOtherBody) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWeightless, Pendulum(), BobNode("Other", 400.0f, 300.0f), HingeNode("Hinge", "Pivot", "Bob"))));
        Step();
        ASSERT_TRUE(JoinsAsB("Hinge", "Bob"));

        ASSERT_NO_FATAL_FAILURE(Write("Hinge", "bodyB", R"("Other")"));
        Step();

        EXPECT_EQ(Counters().jointCount, 1);
        EXPECT_TRUE(JoinsAsB("Hinge", "Other"));
    }

    TEST_F(PhysicsJointTest, ADisabledJointIsNotInTheWorldAndAnEnabledOneKeepsItsZero) {
        // About the bob's own centre, so that its turn moves no anchor
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWeightless, Pendulum(), HingeNode("Hinge", "Pivot", "Bob", {}, R"(<anchorA x="100" y="0"/>)"))));
        Step();

        RevoluteJointComponent& hinge = Component<RevoluteJointComponent>("Hinge");
        hinge.SetEnabled(false);
        Step();
        EXPECT_EQ(Counters().jointCount, 0);

        Require(Node("Bob").FindTransform()).SetRotationDegrees(90.0f);
        hinge.SetEnabled(true);
        Step();
        ASSERT_EQ(Counters().jointCount, 1);
        EXPECT_NEAR(AngleOf("Hinge"), 0.5f * B2_PI, kAngleTolerance);

        // A withheld joint keeps it too
        Write("Hinge", "anchorA.x", "1e30");
        Step();
        ASSERT_EQ(Counters().jointCount, 0);
        Write("Hinge", "anchorA.x", "100");
        Step();
        EXPECT_NEAR(AngleOf("Hinge"), 0.5f * B2_PI, kAngleTolerance);

        // A world built anew measures anew, though its bodies may get the ids of the old ones
        Component<PhysicsWorld2DComponent>("World").SetUnitsPerMeter(50.0f);
        Step();
        EXPECT_NEAR(AngleOf("Hinge"), 0.0f, kAngleTolerance);
    }

    TEST_F(PhysicsJointTest, ADistanceJointOfNoLengthKeepsTheOneItMeasuredOverADisable) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWeightless, Pendulum(), RodNode("Rod", "Pivot", "Bob"))));
        Step();

        DistanceJointComponent& rod = Component<DistanceJointComponent>("Rod");
        rod.SetEnabled(false);
        Require(Node("Bob").FindTransform()).SetPosition2D({400.0f + 3.0f * kArm, 200.0f - kHalfBody});
        Step();
        rod.SetEnabled(true);
        Step();

        EXPECT_NEAR(b2DistanceJoint_GetRestLength(JointOf("Rod")), kArm / Physics().GetState().unitsPerMeter, 1.0e-3f);
    }

    TEST_F(PhysicsJointTest, ContentValidateListsWhatKeepsAJointFromWhatWasWritten) {
        constexpr StringView kPlain = R"(<node name="Plain"><components><component type="TransformComponent"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}{}{}{}{}{}{}", kWorld, Pendulum(), PivotNode("Post", 600.0f, 200.0f), kPlain, HingeNode("Good", "Pivot", "Bob"),
                                            HingeNode("Unnamed", "", "Nowhere"), HingeNode("Bare", "Plain", "Bob[x]"), HingeNode("Twice", "Bob", "Bob"), HingeNode("Still", "Pivot", "Post"),
                                            HingeNode("Far", "Pivot", "Bob", {}, R"(<anchorA x="1e30" y="0"/>)"), HingeNode("Flat", "Pivot", "Bob", {}, R"(<axis x="1" y="0"/>)"),
                                            HingeNode("Wild", "Pivot", "Bob", R"(lowerAngle="20" upperAngle="10" maxMotorTorque="-1")"))));

        const ContentFindings findings = Validate();

        const auto errors = [&findings](StringView node, StringView field, StringView part) { return CountFindings(findings, ContentSeverity::Error, node, field, part); };
        EXPECT_EQ(errors("Unnamed", "bodyA", "is empty"), 1u);
        EXPECT_EQ(errors("Unnamed", "bodyB", "names no node"), 1u);
        EXPECT_EQ(errors("Bare", "bodyA", "holds no RigidBodyComponent"), 1u);
        EXPECT_EQ(errors("Bare", "bodyB", "names no node"), 1u);
        EXPECT_EQ(errors("Twice", "bodyB", "the same body"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Warning, "Still", "", "neither body"), 1u);
        EXPECT_EQ(errors("Far", "anchorA", "not a place"), 1u);
        EXPECT_EQ(errors("Flat", "axis", "no joint"), 1u);
        EXPECT_EQ(errors("Wild", "upperAngle", "the other way round"), 1u);
        EXPECT_EQ(errors("Wild", "maxMotorTorque", "outside"), 1u);
        for (const ContentFinding& finding : findings.GetKept()) {
            EXPECT_NE(finding.node, "Good") << finding.message.c_str();
        }
    }

    TEST_F(PhysicsJointTest, ASliderKeepsToItsAxisAndItsMotorRunsInSceneUnitsUpToTheLimit) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}{}", kWorld, PivotNode("Rail", 400.0f, 200.0f), BobNode("Cart", 400.0f, 200.0f),
                                            SliderNode("Slider", "Rail", "Cart", R"(enableMotor="true" motorSpeed="100" maxMotorForce="10")"), PivotNode("Slope", 900.0f, 200.0f),
                                            BobNode("Sled", 900.0f, 200.0f), SliderNode("Tilted", "Slope", "Sled", {}, R"(<axis x="1" y="1"/>)"))));

        Step(kStepsPerSecond);
        EXPECT_NEAR(CentreFrom("Cart", 400.0f, 200.0f).x, 100.0f, 3.0f);
        EXPECT_NEAR(CentreFrom("Cart", 400.0f, 200.0f).y, 0.0f, kRestTolerance);
        const Vec2 sled = CentreFrom("Sled", 900.0f, 200.0f);
        EXPECT_GT(sled.y, 100.0f);
        EXPECT_NEAR(sled.x, sled.y, kRestTolerance);

        ASSERT_NO_FATAL_FAILURE(Write("Slider", "upperTranslation", "150", "PrismaticJointComponent"));
        ASSERT_NO_FATAL_FAILURE(Write("Slider", "enableLimit", "true", "PrismaticJointComponent"));
        Step(2 * kStepsPerSecond);
        EXPECT_NEAR(CentreFrom("Cart", 400.0f, 200.0f).x, 150.0f, 2.0f);

        Component<PrismaticJointComponent>("Slider").SetMotorSpeed(-100.0f);
        Step(kStepsPerSecond);
        EXPECT_NEAR(CentreFrom("Cart", 400.0f, 200.0f).x, 50.0f, 3.0f);
    }

    TEST_F(PhysicsJointTest, AMirroredNodeMirrorsItsSliderWhoseSpringPullsToTheTarget) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWeightless, PivotNode("Rail", 400.0f, 200.0f), BobNode("Cart", 400.0f, 200.0f),
                                            SliderNode("Slider", "Rail", "Cart", R"(enableSpring="true" springHertz="2" springDampingRatio="1" targetTranslation="80")"))));
        Require(Node("Rail").FindTransform()).SetScale2D({-1.0f, 1.0f});

        Step(3 * kStepsPerSecond);

        EXPECT_NEAR(CentreFrom("Cart", 400.0f, 200.0f).x, -80.0f, 2.0f);
    }

    TEST_F(PhysicsJointTest, ARodKeepsTheLengthItWasMadeAtOrTheOneItIsGiven) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}{}", kWorld, Pendulum(), RodNode("Measured", "Pivot", "Bob"), PivotNode("Post", 900.0f, 200.0f), BobNode("Other", 900.0f + kArm, 200.0f),
                                            RodNode("Given", "Post", "Other", R"(length="150")"))));

        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            Step();
            ASSERT_NEAR(DistanceFrom("Bob", 400.0f, 200.0f), kArm, 2.0f) << "step " << i;
        }

        EXPECT_NEAR(DistanceFrom("Other", 900.0f, 200.0f), 150.0f, 2.0f);
    }

    TEST_F(PhysicsJointTest, AWrittenLengthMovesASleepingPairAndZeroGivesTheMeasuredOneBack) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWeightless, Pendulum(), RodNode("Rod", "Pivot", "Bob"))));
        Step(2 * kStepsPerSecond);
        ASSERT_FALSE(Component<RigidBodyComponent>("Bob").IsAwake());

        DistanceJointComponent& rod = Component<DistanceJointComponent>("Rod");
        rod.SetLength(160.0f);
        Step(2 * kStepsPerSecond);
        EXPECT_NEAR(DistanceFrom("Bob", 400.0f, 200.0f), 160.0f, 2.0f);

        rod.SetLength(0.0f);
        Step(2 * kStepsPerSecond);
        EXPECT_NEAR(DistanceFrom("Bob", 400.0f, 200.0f), kArm, 2.0f);
    }

    TEST_F(PhysicsJointTest, ARopeStopsAtItsMaxLengthWhereALimitWithoutOneLetsGo) {
        constexpr StringView kSlack = R"(enableSpring="true" enableLimit="true" )";
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}{}{}{}", kWorld, PivotNode("Pivot", 400.0f, 200.0f), BobNode("Bob", 400.0f, 220.0f), RodNode("Rope", "Pivot", "Bob", Format(R"({}maxLength="100")", kSlack)),
                        PivotNode("Post", 900.0f, 200.0f), BobNode("Other", 900.0f, 220.0f), RodNode("Strut", "Post", "Other", Format(R"({}minLength="10")", kSlack)))));

        for (int i = 0; i < 2 * kStepsPerSecond; ++i) {
            Step();
            ASSERT_LT(DistanceFrom("Bob", 400.0f, 200.0f), 105.0f) << "step " << i;
        }

        EXPECT_NEAR(DistanceFrom("Bob", 400.0f, 200.0f), 100.0f, 2.0f);
        EXPECT_GT(DistanceFrom("Other", 900.0f, 200.0f), 500.0f);
    }

    TEST_F(PhysicsJointTest, TheMotorOfADistanceJointWithASpringRunsInSceneUnits) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWeightless, Pendulum(), RodNode("Winch", "Pivot", "Bob", R"(enableSpring="true" maxMotorForce="1000")"))));
        Step();

        DistanceJointComponent& winch = Component<DistanceJointComponent>("Winch");
        winch.SetMotorSpeed(50.0f);
        winch.SetMotorEnabled(true);
        Step(kStepsPerSecond);

        EXPECT_NEAR(DistanceFrom("Bob", 400.0f, 200.0f), kArm + 50.0f, 3.0f);
    }

    TEST_F(PhysicsJointTest, AWeldKeepsThePlaceAndTheTurnOfTwoFallingBodies) {
        // The right one is turned a quarter, so that its anchor 60 units down in its own space is the centre of the left one
        ASSERT_NO_FATAL_FAILURE(Load(
            Format("{}{}{}{}", kWorld, BobNode("Left", 400.0f, 200.0f), BobNode("Right", 460.0f, 200.0f), JointNode("WeldJointComponent", "Weld", "Left", "Right", {}, R"(<anchorB x="0" y="60"/>)"))));
        Require(Node("Right").FindTransform()).SetRotationDegrees(90.0f);
        Component<RigidBodyComponent>("Left").SetAngularVelocity({0.0f, 0.0f, 3.0f});

        Step(kStepsPerSecond);

        const b2BodyId leftBody = BodyOf("Left");
        const b2BodyId rightBody = BodyOf("Right");
        ASSERT_TRUE(b2Body_IsValid(leftBody) && b2Body_IsValid(rightBody));
        const b2Pos left = b2Body_GetWorldCenter(leftBody);
        const b2Pos other = b2Body_GetWorldCenter(rightBody);
        EXPECT_GT(b2ToVec2(left).y, 4.0f);
        EXPECT_NEAR(b2Length(b2SubPos(other, left)), 0.6f, 0.02f);
        const b2Rot leftTurn = b2Body_GetRotation(leftBody);
        EXPECT_GT(std::abs(b2Rot_GetAngle(leftTurn)), 0.2f);
        EXPECT_NEAR(b2RelativeAngle(leftTurn, b2Body_GetRotation(rightBody)), 0.5f * B2_PI, kAngleTolerance);
    }

    TEST_F(PhysicsJointTest, AWeldGivesWayOnceItsAngularHertzIsWritten) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, Pendulum(), JointNode("WeldJointComponent", "Weld", "Pivot", "Bob", {}, kAtPivot))));
        Step(kStepsPerSecond);
        ASSERT_NEAR(CentreFrom("Bob", 400.0f, 200.0f).y, 0.0f, 5.0f);

        ASSERT_NO_FATAL_FAILURE(Write("Weld", "angularHertz", "0.5", "WeldJointComponent"));
        ASSERT_NO_FATAL_FAILURE(Write("Weld", "angularDampingRatio", "1", "WeldJointComponent"));
        Step(3 * kStepsPerSecond);

        EXPECT_GT(CentreFrom("Bob", 400.0f, 200.0f).y, 50.0f);
    }

    TEST_F(PhysicsJointTest, ValuesTheOtherKindsCannotTakeAreFindingsAndDoNotAssert) {
        constexpr StringView kSquashed = R"(<node name="Squashed"><components><component type="TransformComponent" x="600" y="200" scaleX="0"/><component type="RigidBodyComponent" bodyType="Static"/>
            </components></node>)";
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}{}{}{}{}{}", kWorld, Pendulum(), kSquashed,
                        SliderNode("Slider", "Pivot", "Bob", R"(enableLimit="true" lowerTranslation="20" upperTranslation="10" maxMotorForce="-1" targetTranslation="1e30" motorSpeed="1e30")"),
                        SliderNode("Unset", "Pivot", "Bob", {}, {}), SliderNode("Flat", "Squashed", "Bob"),
                        RodNode("Rod", "Pivot", "Bob", R"(length="-5" enableSpring="true" enableLimit="true" minLength="20" maxLength="10")"), RodNode("Reel", "Pivot", "Bob", R"(maxMotorForce="-1")"),
                        JointNode("WeldJointComponent", "Weld", "Pivot", "Bob", R"(linearHertz="-1" angularDampingRatio="-1")"))));

        Step(3);
        const ContentFindings findings = Validate();

        EXPECT_EQ(Counters().jointCount, 4);
        const auto errors = [&findings](StringView node, StringView field, StringView part) { return CountFindings(findings, ContentSeverity::Error, node, field, part); };
        EXPECT_EQ(errors("Slider", "upperTranslation", "the other way round"), 1u);
        EXPECT_EQ(errors("Slider", "maxMotorForce", "outside"), 1u);
        EXPECT_EQ(errors("Slider", "targetTranslation", "outside"), 1u);
        EXPECT_EQ(errors("Slider", "motorSpeed", "outside"), 1u);
        EXPECT_EQ(errors("Unset", "axis", "no joint"), 1u);
        EXPECT_EQ(errors("Flat", "axis", "no joint"), 1u);
        EXPECT_EQ(errors("Rod", "length", "outside"), 1u);
        EXPECT_EQ(errors("Rod", "maxLength", "the other way round"), 1u);
        EXPECT_EQ(errors("Reel", "maxMotorForce", "outside"), 1u);
        EXPECT_EQ(errors("Weld", "linearHertz", "outside"), 1u);
        EXPECT_EQ(errors("Weld", "angularDampingRatio", "outside"), 1u);
    }

    TEST_F(PhysicsJointTest, ANodeFileIsAskedForItsPathsButNotWhereTheyLead) {
        const String text = HingeNode("Hinge", "", "Nowhere");
        pugi::xml_document document;
        ASSERT_TRUE(document.load_buffer(text.data(), text.size()));
        const IntrusivePtr<SceneNode> node = DeserializeNode(document.document_element(), "test");
        ComponentProblems problems;

        Require(Require(node).GetComponent<RevoluteJointComponent>()).ReportProblems(*node, problems);

        ASSERT_EQ(problems.GetAll().size(), 1u);
        EXPECT_EQ(problems.GetAll().front().field, "bodyA");
    }

}  // namespace BECore::Tests
