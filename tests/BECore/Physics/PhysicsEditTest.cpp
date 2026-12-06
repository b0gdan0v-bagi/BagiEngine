// A physics world while it runs: writes from outside, colliders below their body and what is refused.

#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/SceneValidate.h>
#include <BECore/Widgets/ContentFindings.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/PhysicsWorld2DComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();

        constexpr StringView kStillWorld = R"(<node name="World"><components><component type="PhysicsWorld2DComponent"><gravity x="0" y="0"/></component></components></node>)";

        /// A node of 40 by 40 whose pivot is its middle, with @p components after its transform and rect, and @p children
        String BoxNode(StringView name, float x, float y, StringView components, StringView children = {}) {
            return Format(
                R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RectComponent" width="40" height="40"/>{}</components><children>{}</children></node>)",
                name, x, y, components, children);
        }

        class PhysicsEditTest : public PhysicsSceneTest {
        protected:
            template <typename T>
            void Write(T& component, StringView field, const PropertyValue& value) {
                ASSERT_TRUE(SetProperty(TypedRef::Of(component), field, value, {.allowInterning = true}).has_value()) << String(field).c_str();
            }

            const PhysicsBodyRecord& BodyRecord(StringView node) const {
                return Physics().GetState().bodies.Get(Component<RigidBodyComponent>(node));
            }

            b2BodyId BodyOf(StringView node) const {
                return BodyRecord(node).body;
            }

            template <typename T = BoxColliderComponent>
            b2ShapeId ShapeOf(StringView node) const {
                return Physics().GetState().colliders.Get(Component<T>(node)).shape;
            }

            /// The width of the box shape of @p node as its body holds it, in scene units
            float ShapeWidth(StringView node) const {
                const b2Polygon polygon = b2Shape_GetPolygon(ShapeOf(node));
                float least = polygon.vertices[0].x;
                float most = least;
                for (int i = 1; i < polygon.count; ++i) {
                    least = eastl::min(least, polygon.vertices[i].x);
                    most = eastl::max(most, polygon.vertices[i].x);
                }
                return (most - least) * Physics().GetState().unitsPerMeter;
            }

            ContentFindings Validate() const {
                ContentFindings findings;
                ValidateSceneContent(Main(), {}, findings);
                return findings;
            }

            static size_t CountFindings(const ContentFindings& findings, ContentSeverity severity, StringView node, StringView field, StringView part) {
                size_t count = 0;
                for (const ContentFinding& finding : findings.GetKept()) {
                    const bool matches = finding.kind == ContentFindingKind::Component && finding.severity == severity && finding.node == node && finding.field == field;
                    count += matches && StringView(finding.message).find(part) != StringView::npos ? 1 : 0;
                }
                return count;
            }

            static size_t Errors(const LogRecorder& log, std::initializer_list<StringView> parts) {
                LogEvent::Flush();
                return log.Count(LogLevel::Error, parts);
            }
        };

    }  // namespace

    TEST_F(PhysicsEditTest, AWriteOfTheTransformOrTheBoxTeleportsABodyWhichKeepsItsVelocity) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, BallNode("Free", 0.0f, 0.0f))));
        Step(kStepsPerSecond / 2);
        const float speed = Component<RigidBodyComponent>("Free").GetLinearVelocity().y;
        ASSERT_GT(speed, 100.0f);

        Require(Node("Free").FindTransform()).SetPosition2D({500.0f, -300.0f});
        Step();

        EXPECT_EQ(PositionOf("Free").x, 500.0f);
        EXPECT_NEAR(PositionOf("Free").y, -300.0f + speed / kStepsPerSecond, 0.5f);
        EXPECT_GT(Component<RigidBodyComponent>("Free").GetLinearVelocity().y, speed);

        // The pivot moved to the corner: the origin of the body is where the box now has it
        Require(Node("Free").FindRect()).SetPivot({0.0f, 0.0f});
        Step();
        const b2Pos origin = b2Body_GetPosition(BodyOf("Free"));
        EXPECT_NEAR(origin.x * 100.0f, 500.0f, 0.01f);
        EXPECT_NEAR(origin.y * 100.0f, PositionOf("Free").y, 0.01f);
    }

    TEST_F(PhysicsEditTest, AWrittenFieldReachesTheLiveBodyAndSoDoesItsUndo) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, BallNode("Free", 0.0f, 0.0f))));
        RigidBodyComponent& body = Component<RigidBodyComponent>("Free");
        Step(8);

        SceneEditHistory history;
        history.Bind(Main());
        SceneEditCapture capture;
        IComponent* const edited[] = {&body};
        history.BeginEdit(Main(), capture, edited);
        ASSERT_NO_FATAL_FAILURE(Write(body, "gravityScale", PropertyValue(0.0)));
        body.OnPropertyWritten("gravityScale");
        ASSERT_TRUE(history.CommitEdit(Main(), capture, "No weight"));
        const float coasting = body.GetLinearVelocity().y;
        Step(8);
        EXPECT_EQ(body.GetLinearVelocity().y, coasting);

        static_cast<void>(history.Undo(Main()));
        Step(8);
        EXPECT_GT(body.GetLinearVelocity().y, coasting);

        // The inspector names no field: only what changed is applied, so the velocity reached so far stays
        const float reached = body.GetLinearVelocity().y;
        ASSERT_NO_FATAL_FAILURE(Write(body, "linearDamping", PropertyValue(0.5)));
        body.OnPropertyWritten({});
        EXPECT_EQ(body.GetLinearVelocity().y, reached);
        EXPECT_EQ(b2Body_GetLinearDamping(BodyOf("Free")), 0.5f);

        ASSERT_NO_FATAL_FAILURE(Write(body, "linearVelocity.x", PropertyValue(64.0)));
        body.OnPropertyWritten("linearVelocity");
        EXPECT_EQ(body.GetLinearVelocity().x, 64.0f);
        EXPECT_EQ(body.GetLinearVelocity().y, 0.0f);

        ASSERT_NO_FATAL_FAILURE(Write(body, "bodyType", PropertyValue(String("Static"))));
        body.OnPropertyWritten("bodyType");
        const float stopped = PositionOf("Free").y;
        Step(8);
        EXPECT_EQ(PositionOf("Free").y, stopped);

        SphereColliderComponent& collider = Component<SphereColliderComponent>("Free");
        ASSERT_NO_FATAL_FAILURE(Write(body, "bodyType", PropertyValue(String("Dynamic"))));
        body.OnPropertyWritten("bodyType");
        Step();
        const float mass = b2Body_GetMass(BodyOf("Free"));
        ASSERT_NO_FATAL_FAILURE(Write(collider, "density", PropertyValue(3.0)));
        collider.OnPropertyWritten("density");
        Step();
        EXPECT_NEAR(b2Body_GetMass(BodyOf("Free")), 3.0f * mass, 0.001f * mass);
        EXPECT_EQ(Counters().shapeCount, 1);
    }

    TEST_F(PhysicsEditTest, AStaticBodyMovedFromOutsideWakesWhatSleptOnItAndWhatItNowTouches) {
        const String wall = BoxNode("Wall", 2000.0f, 360.0f, R"(<component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent"/>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld, kFloor, kBall, wall)));
        Step(kSettleSteps);
        ASSERT_FALSE(Component<RigidBodyComponent>("Ball").IsAwake());

        // Into the side of the sleeping ball, which it pushes out
        Require(Node("Wall").FindTransform()).SetPosition2D({350.0f, 360.0f});
        Step(kStepsPerSecond);
        EXPECT_GT(PositionOf("Ball").x, 388.0f);

        Step(kSettleSteps);
        ASSERT_FALSE(Component<RigidBodyComponent>("Ball").IsAwake());
        Require(Node("Floor").FindTransform()).SetPosition2D({4000.0f, 400.0f});
        Step(kStepsPerSecond);
        EXPECT_GT(PositionOf("Ball").y, 450.0f);
    }

    TEST_F(PhysicsEditTest, AKinematicChildIsDrivenByItsMovingParentAndPushes) {
        const String paddle = BoxNode("Paddle", 0.0f, 0.0f, R"(<component type="RigidBodyComponent" bodyType="Kinematic"/><component type="BoxColliderComponent"/>)");
        const String carrier = Format(R"(<node name="Carrier"><components><component type="TransformComponent"/></components><children>{}</children></node>)", paddle);
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kStillWorld, carrier, BallNode("Ball", 60.0f, 0.0f))));
        Step();
        TransformComponent& moved = Require(Node("Carrier").FindTransform());

        for (int i = 1; i <= kStepsPerSecond; ++i) {
            moved.SetPosition2D({2.0f * i, 0.0f});
            Step();
        }

        // The node says what it said, and the body is where that puts it, at rest of its own
        EXPECT_EQ(PositionOf("Paddle").x, 0.0f);
        EXPECT_EQ(PositionOf("Paddle").y, 0.0f);
        EXPECT_NEAR(b2Body_GetPosition(BodyOf("Paddle")).x, 1.48f, 0.001f);
        EXPECT_EQ(Component<RigidBodyComponent>("Paddle").GetLinearVelocity(), Vec3{});
        EXPECT_GT(PositionOf("Ball").x, 128.0f + 39.0f);

        // Its own velocity goes on while the parent carries it
        Component<RigidBodyComponent>("Paddle").SetLinearVelocity({0.0f, 64.0f, 0.0f});
        for (int i = 1; i <= kStepsPerSecond; ++i) {
            moved.SetPosition2D({128.0f + 2.0f * i, 0.0f});
            Step();
        }
        EXPECT_NEAR(PositionOf("Paddle").x, 0.0f, 0.01f);
        EXPECT_NEAR(PositionOf("Paddle").y, 64.0f, 0.01f);
        EXPECT_EQ(Component<RigidBodyComponent>("Paddle").GetLinearVelocity().y, 64.0f);
        EXPECT_NEAR(b2Body_GetPosition(BodyOf("Paddle")).x, 2.76f, 0.001f);
    }

    TEST_F(PhysicsEditTest, TheCollidersBelowABodyAreItsShapesAndFollowTheirNodes) {
        const String left = BoxNode("Left", -60.0f, 0.0f, R"(<component type="BoxColliderComponent"/>)");
        const String right = BoxNode("Right", 60.0f, 0.0f, R"(<component type="BoxColliderComponent"/>)");
        const String dumbbell = BoxNode("Dumbbell", 380.0f, 200.0f, R"(<component type="RigidBodyComponent"/>)", Format("{}{}", left, right));
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, kFloor, dumbbell)));

        Step(kSettleSteps);

        EXPECT_EQ(Counters().bodyCount, 2);
        EXPECT_EQ(Counters().shapeCount, 3);
        EXPECT_NEAR(PositionOf("Dumbbell").y, 360.0f, kRestTolerance);
        EXPECT_EQ(PositionOf("Left").x, -60.0f);
        EXPECT_NEAR(ShapeWidth("Left"), 40.0f, 0.01f);

        // The chain between a collider and its body places and sizes the shape; the sign of the collider's own scale mirrors it
        Require(Node("Left").FindTransform()).SetScale2D({-2.0f, 1.0f});
        Step();
        EXPECT_NEAR(ShapeWidth("Left"), 80.0f, 0.01f);
        EXPECT_NEAR(ShapeWidth("Right"), 40.0f, 0.01f);
        EXPECT_EQ(Counters().shapeCount, 3);
    }

    TEST_F(PhysicsEditTest, AColliderGoesToTheNearestBodyAboveItWhereverItIsMoved) {
        const String part = BoxNode("Part", 0.0f, 0.0f, R"(<component type="BoxColliderComponent"/>)");
        const String holder = Format(R"(<node name="Holder"><components><component type="TransformComponent" scaleX="2" scaleY="2"/></components><children>{}</children></node>)", part);
        const String first = BoxNode("First", 0.0f, 0.0f, R"(<component type="RigidBodyComponent" bodyType="Static"/>)", holder);
        const String second = BoxNode("Second", 500.0f, 0.0f, R"(<component type="RigidBodyComponent" bodyType="Static"/>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, first, second)));
        Step();
        ASSERT_EQ(Counters().shapeCount, 1);
        EXPECT_TRUE(B2_ID_EQUALS(b2Shape_GetBody(ShapeOf("Part")), BodyOf("First")));
        EXPECT_NEAR(ShapeWidth("Part"), 80.0f, 0.01f);

        ASSERT_TRUE(Main().MoveNode(Node("Part"), &Node("Second")));
        Step();
        EXPECT_EQ(Counters().shapeCount, 1);
        EXPECT_TRUE(B2_ID_EQUALS(b2Shape_GetBody(ShapeOf("Part")), BodyOf("Second")));
        EXPECT_NEAR(ShapeWidth("Part"), 40.0f, 0.01f);

        // A body of its own takes the collider, and gives it back when it leaves
        Node("Part").AddComponent(BECore::New<RigidBodyComponent>());
        Step();
        EXPECT_EQ(Counters().shapeCount, 1);
        EXPECT_TRUE(B2_ID_EQUALS(b2Shape_GetBody(ShapeOf("Part")), BodyOf("Part")));
        Node("Part").RemoveComponent("RigidBodyComponent"_intern);
        Step();
        EXPECT_EQ(Counters().shapeCount, 1);
        EXPECT_TRUE(B2_ID_EQUALS(b2Shape_GetBody(ShapeOf("Part")), BodyOf("Second")));
    }

    TEST_F(PhysicsEditTest, ADynamicBodyUnderAMovingOneIsRefusedUntilTheParentStands) {
        const String child = BoxNode("Child", 100.0f, 0.0f, R"(<component type="RigidBodyComponent"/><component type="BoxColliderComponent"/>)");
        const String parent = BoxNode("Parent", 0.0f, 0.0f, R"(<component type="RigidBodyComponent" bodyType="Kinematic"/>)", child);
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, parent)));
        LogRecorder log;

        Step(4);

        EXPECT_EQ(Counters().bodyCount, 1);
        EXPECT_EQ(Counters().shapeCount, 0);
        EXPECT_EQ(Errors(log, {"Parent/Child", "a dynamic body under a moving parent is refused: 'Parent'"}), 1u);
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "Parent/Child", "bodyType", "under a moving parent is refused: 'Parent'"), 1u);

        RigidBodyComponent& body = Component<RigidBodyComponent>("Parent");
        ASSERT_NO_FATAL_FAILURE(Write(body, "bodyType", PropertyValue(String("Static"))));
        body.OnPropertyWritten("bodyType");
        Step();
        EXPECT_EQ(Counters().bodyCount, 2);
        EXPECT_EQ(Counters().shapeCount, 1);
        EXPECT_EQ(CountFindings(Validate(), ContentSeverity::Error, "Parent/Child", "bodyType", "refused"), 0u);

        // A move can bring the cause back
        Insert(BoxNode("Mover", 0.0f, 0.0f, R"(<component type="RigidBodyComponent" bodyType="Kinematic"/>)"));
        ASSERT_TRUE(Main().MoveNode(Node("Child"), &Node("Mover")));
        Step(2);
        EXPECT_EQ(Counters().bodyCount, 2);
        EXPECT_EQ(Errors(log, {"under a moving parent is refused: 'Mover'"}), 1u);
    }

    TEST_F(PhysicsEditTest, AnUnevenScaleABodyWithoutATransformAndAnUnfittedColliderAreRefused) {
        const String child = BoxNode("Child", 100.0f, 0.0f, R"(<component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent"/>)");
        const String stretched = Format(R"(<node name="Stretched"><components><component type="TransformComponent" scaleX="2"/></components><children>{}</children></node>)", child);
        const String part = BoxNode("Part", 0.0f, 0.0f, R"(<component type="BoxColliderComponent"/>)");
        const String mirror = Format(R"(<node name="Mirror"><components><component type="TransformComponent" scaleX="-1" scaleY="-1"/></components><children>{}</children></node>)", part);
        const String owner = BoxNode("Owner", 0.0f, 0.0f, R"(<component type="RigidBodyComponent" bodyType="Static"/>)", mirror);
        constexpr StringView kBare = R"(<node name="Bare"><components><component type="RigidBodyComponent"/></components></node>)";
        constexpr StringView kUnfitted =
            R"(<node name="Unfitted"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Static"/><component type="SphereColliderComponent"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld, stretched, owner, kBare, kUnfitted)));
        LogRecorder log;

        Step(4);

        // The bodies of Owner and Unfitted, with no shape on either
        EXPECT_EQ(Counters().bodyCount, 2);
        EXPECT_EQ(Counters().shapeCount, 0);
        EXPECT_EQ(Errors(log, {"Stretched/Child", "scale above the body is not even and positive"}), 1u);
        EXPECT_EQ(Errors(log, {"Owner/Mirror/Part", "scale between the body and the collider"}), 1u);
        EXPECT_EQ(Errors(log, {"Bare", "needs a TransformComponent"}), 1u);
        EXPECT_EQ(Errors(log, {"Unfitted", "'radius' of 0 fits the box of the node"}), 1u);
        const ContentFindings findings = Validate();
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Stretched/Child", "", "scale above the body"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Owner/Mirror/Part", "", "between the body and the collider"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Bare", "", "needs a TransformComponent"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Unfitted", "radius", "no RectComponent"), 1u);

        Require(Node("Stretched").FindTransform()).SetScale2D({2.0f, 2.0f});
        Require(Node("Mirror").FindTransform()).SetScale2D({1.0f, 1.0f});
        Node("Bare").AddComponent(BECore::New<TransformComponent>());
        Node("Unfitted").AddComponent(BECore::New<RectComponent>());
        Step();
        EXPECT_EQ(Counters().bodyCount, 4);
        EXPECT_EQ(Counters().shapeCount, 3);
    }

    TEST_F(PhysicsEditTest, ValidationWarnsOfWhatTakesNoPartAndRefusesASecondWorld) {
        const String loose = BoxNode("Loose", 0.0f, 0.0f, R"(<component type="BoxColliderComponent"/>)");
        const String body = BoxNode(
            "Body", 100.0f, 0.0f,
            R"(<component type="RigidBodyComponent"/><component type="BoxColliderComponent" collisionLayer="Walls"><collisionMask><item value="Walls"/><item value="Default"/><item value="Gohsts"/></collisionMask></component>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", loose, body)));

        const ContentFindings without = Validate();
        EXPECT_EQ(CountFindings(without, ContentSeverity::Warning, "Loose", "", "takes no part"), 1u);
        EXPECT_EQ(CountFindings(without, ContentSeverity::Warning, "Body", "", "no PhysicsWorld2DComponent"), 1u);
        EXPECT_EQ(CountFindings(without, ContentSeverity::Warning, "Body", "collisionMask", "'Gohsts'"), 1u);
        // "Walls" and "Default" are layers of colliders of the scene
        EXPECT_EQ(without.GetKept().size(), 3u);

        LogRecorder log;
        Insert(kWorld);
        Insert(R"(<node name="Other"><components><component type="PhysicsWorld2DComponent"/></components></node>)");
        EXPECT_EQ(Errors(log, {"Other", "'World'", "does nothing"}), 1u);
        const ContentFindings with = Validate();
        EXPECT_EQ(CountFindings(with, ContentSeverity::Error, "Other", "", "'World'"), 1u);
        EXPECT_EQ(CountFindings(with, ContentSeverity::Warning, "Body", "", "no PhysicsWorld2DComponent"), 0u);
    }

    TEST_F(PhysicsEditTest, ANodeFileIsCheckedFromItsOwnTreeWithNoScene) {
        const String child = BoxNode("Child", 100.0f, 0.0f, R"(<component type="RigidBodyComponent"/><component type="SphereColliderComponent" radius="0.001"/>)");
        const String file = Format(
            R"(<node name="Parent" contentVersion="{}"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Kinematic"/></components><children>{}</children></node>)",
            kContentVersion, child);

        ContentFindings findings;
        ValidateNodeFileContent("nodes/Parent"_intern, file, {}, findings);

        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Child", "bodyType", "under a moving parent"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Child", "radius", "least Box2D holds"), 1u);
        // Nothing is said of the world, which only the scene of an instance knows
        EXPECT_EQ(findings.GetKept().size(), 2u);
    }

    TEST_F(PhysicsEditTest, NoBadValueOfContentReachesAnAssertionOfBox2d) {
        constexpr StringView kBadWorld = R"(<node name="World"><components><component type="PhysicsWorld2DComponent" unitsPerMeter="0" subSteps="100000"/></components></node>)";
        const String bad = BoxNode(
            "Bad", 0.0f, 0.0f, R"(<component type="RigidBodyComponent" linearDamping="-1" angularDamping="-2"/><component type="BoxColliderComponent" density="-5" friction="-1" restitution="-1"/>)");
        const String tiny = BoxNode("Tiny", 100.0f, 0.0f, R"(<component type="RigidBodyComponent"/><component type="SphereColliderComponent" radius="0.001"/>)");
        const String vast = BoxNode("Vast", 200.0f, 0.0f, R"(<component type="RigidBodyComponent"/><component type="BoxColliderComponent"><size x="1e30" y="1e30"/></component>)");
        const String away = BoxNode("Away", 1e30f, 0.0f, R"(<component type="RigidBodyComponent"/><component type="BoxColliderComponent"/>)");
        LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kBadWorld, bad, tiny, vast, away)));

        const ContentFindings findings = Validate();
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "World", "unitsPerMeter", "not above 0"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "World", "subSteps", "100000"), 1u);
        for (const StringView field : {"linearDamping", "angularDamping", "density", "friction", "restitution"}) {
            EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Bad", field, field), 1u) << String(field).c_str();
        }
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Tiny", "radius", "least Box2D holds"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Vast", "size", "farther"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Away", "", "farther"), 1u);

        Step(8);

        EXPECT_EQ(Physics().GetState().unitsPerMeter, 100.0f);
        EXPECT_EQ(Counters().bodyCount, 3);
        EXPECT_EQ(Counters().shapeCount, 1);
        EXPECT_EQ(Errors(log, {"World", "unitsPerMeter"}), 1u);
        EXPECT_EQ(Errors(log, {"World", "subSteps"}), 1u);
        for (const StringView field : {"linearDamping", "angularDamping", "density", "friction", "restitution"}) {
            EXPECT_EQ(Errors(log, {"'Bad'", field}), 1u) << String(field).c_str();
        }
        EXPECT_EQ(Errors(log, {"'Tiny'", "radius"}), 1u);
        EXPECT_EQ(Errors(log, {"'Vast'", "size"}), 1u);
        EXPECT_EQ(Errors(log, {"'Away'", "farther"}), 1u);

        // What code and clients write into a live world
        RigidBodyComponent& body = Component<RigidBodyComponent>("Bad");
        body.SetLinearVelocity({kNan, kInfinity, 0.0f});
        body.SetAngularVelocity({0.0f, 0.0f, kNan});
        EXPECT_EQ(body.GetLinearVelocity(), Vec3{});
        // The write by name refuses a number that is not finite, so a client's worst is a finite one
        for (const StringView field : {"linearDamping", "angularDamping", "gravityScale"}) {
            ASSERT_NO_FATAL_FAILURE(Write(body, field, PropertyValue(-1e30)));
            body.OnPropertyWritten(field);
        }
        BoxColliderComponent& collider = Component<BoxColliderComponent>("Bad");
        for (const StringView field : {"density", "friction", "restitution", "offset.x", "size.x"}) {
            ASSERT_NO_FATAL_FAILURE(Write(collider, field, PropertyValue(-1e30)));
            collider.OnPropertyWritten(field);
            Step();
        }
        PhysicsWorld2DComponent& world = Component<PhysicsWorld2DComponent>("World");
        world.SetGravity({kNan, kInfinity, 0.0f});
        world.SetUnitsPerMeter(kNan);
        world.SetSubSteps(-3);
        Step();

        TransformComponent& transform = Require(Node("Bad").FindTransform());
        for (const float value : {kNan, kInfinity, -1e38f}) {
            transform.SetPosition2D({value, 0.0f});
            Step();
        }
        transform.SetPosition2D({0.0f, 0.0f});
        for (const float value : {kNan, kInfinity, 1e38f, 1e-38f, 0.0f}) {
            transform.SetScale2D({value, 1.0f});
            Step();
        }
        transform.SetScale2D({1.0f, 1.0f});
        transform.SetRotation({kNan, kNan, kNan, kNan});
        Step();
        Require(Node("Bad").FindRect()).SetPivot({kNan, 0.5f});
        Step();
        Require(Node("Bad").FindRect()).SetPivot({0.5f, 0.5f});
        Require(Node("Bad").FindRect()).SetSize({kInfinity, 40.0f});
        Step();

        // And the body is back once the numbers are
        Require(Node("Bad").FindRect()).SetSize({40.0f, 40.0f});
        ASSERT_NO_FATAL_FAILURE(Write(collider, "offset.x", PropertyValue(0.0)));
        ASSERT_NO_FATAL_FAILURE(Write(collider, "size.x", PropertyValue(0.0)));
        collider.OnPropertyWritten({});
        Step(2);
        EXPECT_TRUE(b2Body_IsValid(BodyOf("Bad")));
        EXPECT_EQ(Counters().shapeCount, 1);
    }

}  // namespace BECore::Tests
