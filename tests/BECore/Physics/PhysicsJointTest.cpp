// The joints of a physics world: what a joint component makes of the bodies it names, and when there is none.

#include <BECore/Control/ControlService.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneControl.h>
#include <Common/ControlTestSupport.h>
#include <Common/LogRecorder.h>
#include <Physics/Components/RevoluteJointComponent.h>
#include <Physics/Internal/PhysicsWorld2DState.h>
#include <box2d/box2d.h>
#include <gtest/gtest.h>
#include <limits>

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

        String HingeNode(StringView name, StringView bodyA, StringView bodyB, StringView attributes = {}, StringView children = kAtPivot) {
            return Format(R"(<node name="{}"><components><component type="RevoluteJointComponent" bodyA="{}" bodyB="{}" {}>{}</component></components></node>)", name, bodyA, bodyB, attributes,
                          children);
        }

        /// A pivot at (400, 200) and a bob an arm to the right of it
        String Pendulum() {
            return Format("{}{}", PivotNode("Pivot", 400.0f, 200.0f), BobNode("Bob", 400.0f + kArm, 200.0f));
        }

        class PhysicsJointTest : public PhysicsSceneTest {
        protected:
            b2JointId JointOf(StringView node) const {
                const SceneNode& holder = Node(node);
                for (const PhysicsJointRecord& record : Physics().GetState().joints.GetAll()) {
                    if (record.component != nullptr && &record.component->GetNode() == &holder) {
                        return record.joint;
                    }
                }
                return b2_nullJointId;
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

            /// `scene_set` of the field @p field of the hinge of @p node to the JSON @p value
            void Write(StringView node, StringView field, StringView value) {
                ControlService service;
                RegisterSceneControl(service, [this] { return &Main(); });
                const String params = Format(R"({{"node":"{}","component":"RevoluteJointComponent","path":"{}","value":{}}})", node, field, value);
                const ControlReply written = CallControlText(service, 1, "scene_set", params);
                ASSERT_TRUE(written.IsOk()) << written.ErrorMessage().c_str();
            }

            float AngleOf(StringView node) const {
                return b2RevoluteJoint_GetCurrentAngle(JointOf(node));
            }

            /// Where the centre of the box of @p node is, from (@p x, @p y)
            Vec2 CentreFrom(StringView node, float x, float y) const {
                const Vec2 corner = PositionOf(node);
                return {corner.x + kHalfBody - x, corner.y + kHalfBody - y};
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
        EXPECT_NEAR(b2RevoluteJoint_GetLowerLimit(JointOf("Hinge")), -178.0f * B2_PI / 180.0f, kAngleTolerance);
        EXPECT_NEAR(b2RevoluteJoint_GetUpperLimit(JointOf("Hinge")), 178.0f * B2_PI / 180.0f, kAngleTolerance);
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
        ASSERT_TRUE(B2_ID_EQUALS(b2Joint_GetBodyB(JointOf("Hinge")), BodyOf("Bob")));

        ASSERT_NO_FATAL_FAILURE(Write("Hinge", "bodyB", R"("Other")"));
        Step();

        EXPECT_EQ(Counters().jointCount, 1);
        EXPECT_TRUE(B2_ID_EQUALS(b2Joint_GetBodyB(JointOf("Hinge")), BodyOf("Other")));
    }

    TEST_F(PhysicsJointTest, ADisabledJointIsNotInTheWorldAndAnEnabledOneIsMadeAsNew) {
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
        EXPECT_NEAR(AngleOf("Hinge"), 0.0f, kAngleTolerance);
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
