// The capsule, the polygon and the chain: where a ball comes to rest on each, what the point lists may hold and what a save keeps of them.

#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <Common/Printers.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/Chain2DColliderComponent.h>
#include <Physics/Components/ConvexHullColliderComponent.h>
#include <Physics/Components/MeshColliderComponent.h>
#include <Physics/Components/Polygon2DColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>

namespace BECore::Tests {

    namespace {

        /// A static body of @p width by @p height in scene units whose box is centred on (400, 400) (the position of a node is the corner of its box), with @p transform as more attributes of its
        /// transform and @p collider as its shape
        String StaticNode(StringView name, float width, float height, StringView collider, StringView transform = {}) {
            return Format(
                R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" {}/><component type="RectComponent" width="{}" height="{}"/>
                <component type="RigidBodyComponent" bodyType="Static"/>{}</components></node>)",
                name, 400.0f - 0.5f * width, 400.0f - 0.5f * height, transform, width, height, collider);
        }

        /// A ball of radius 20 dropped from far above with its centre at x = 400
        String Ball() {
            return BallNode("Ball", 380.0f, 100.0f);
        }

        constexpr float kBallSize = 40.0f;

        constexpr StringView kFlatPoints = R"(<points><item x="-100" y="-20"/><item x="100" y="-20"/><item x="100" y="20"/><item x="-100" y="20"/></points>)";

        class PhysicsShapeTest : public PhysicsSceneTest {
        protected:
            /// The ball at rest with the bottom of its box on the height @p surface
            void ExpectBallOn(float surface) {
                EXPECT_NEAR(PositionOf("Ball").x, 380.0f, kRestTolerance);
                EXPECT_NEAR(PositionOf("Ball").y, surface - kBallSize, kRestTolerance);
            }

            void ExpectFallsThrough() {
                EXPECT_GT(PositionOf("Ball").y, 600.0f);
            }

            template <typename T>
            const PhysicsColliderRecord& Record(StringView node) const {
                return Physics().GetState().colliders.Get(Component<T>(node));
            }

            static size_t Warnings(const ContentFindings& findings, StringView node, StringView field, StringView part) {
                return CountFindings(findings, ContentSeverity::Warning, node, field, part);
            }

            static size_t Errors(const ContentFindings& findings, StringView node, StringView field, StringView part) {
                return CountFindings(findings, ContentSeverity::Error, node, field, part);
            }
        };

    }  // namespace

    TEST_F(PhysicsShapeTest, ABallRestsOnACapsuleWhoseSizeIsTheBoxOfItsNodeOrItsOwn) {
        constexpr StringView kFit = R"(<component type="CapsuleColliderComponent" axis="X"/>)";
        constexpr StringView kOwn = R"(<component type="CapsuleColliderComponent" axis="X" radius="10" height="100"/>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ground", 200.0f, 40.0f, kFit), Ball())));
        Step(kSettleSteps);
        ExpectBallOn(380.0f);
        EXPECT_EQ(b2Shape_GetType(Record<CapsuleColliderComponent>("Ground").shape), b2_capsuleShape);

        // A radius of 10 round a segment of 80: the top is 10 above the middle of the node
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ground", 200.0f, 40.0f, kOwn), Ball())));
        Step(kSettleSteps);
        ExpectBallOn(390.0f);
    }

    TEST_F(PhysicsShapeTest, ACapsuleKeepsItsMeasuresThroughAScaleAndAnOffset) {
        constexpr StringView kShape = R"(<component type="CapsuleColliderComponent" axis="X" radius="10" height="100"><offset x="0" y="-10"/></component>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ground", 100.0f, 20.0f, kShape, R"(scaleX="2" scaleY="2")"), Ball())));

        Step(kSettleSteps);

        // The middle is 20 above the node, the radius is 20 and the length 200 end to end: the top of it is at 360
        ExpectBallOn(360.0f);
    }

    TEST_F(PhysicsShapeTest, ACapsuleAlongYStandsUpAndAlongZOrWhenShortIsACircle) {
        constexpr StringView kUpright = R"(<component type="CapsuleColliderComponent"/>)";
        constexpr StringView kInto = R"(<component type="CapsuleColliderComponent" axis="Z"/>)";
        constexpr StringView kShort = R"(<component type="CapsuleColliderComponent" radius="20" height="40"/>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld, StaticNode("Upright", 40.0f, 200.0f, kUpright), StaticNode("Into", 40.0f, 200.0f, kInto), StaticNode("Short", 40.0f, 200.0f, kShort))));
        Step();

        const float perMeter = Physics().GetState().unitsPerMeter;
        const b2Capsule upright = b2Shape_GetCapsule(Record<CapsuleColliderComponent>("Upright").shape);
        EXPECT_NEAR(upright.radius * perMeter, 20.0f, 0.01f);
        EXPECT_NEAR(upright.center1.x, 0.0f, 0.0001f);
        EXPECT_NEAR(std::abs(upright.center1.y) * perMeter, 80.0f, 0.01f);
        EXPECT_NEAR(upright.center1.y, -upright.center2.y, 0.0001f);
        // Along Z the radius is the smaller half side of the box, which here is the width
        const b2ShapeId into = Record<CapsuleColliderComponent>("Into").shape;
        ASSERT_EQ(b2Shape_GetType(into), b2_circleShape);
        EXPECT_NEAR(b2Shape_GetCircle(into).radius * perMeter, 20.0f, 0.01f);
        EXPECT_EQ(b2Shape_GetType(Record<CapsuleColliderComponent>("Short").shape), b2_circleShape);
    }

    TEST_F(PhysicsShapeTest, ACapsuleWithANegativeHeightIsRefused) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, StaticNode("Bad", 40.0f, 40.0f, R"(<component type="CapsuleColliderComponent" height="-5"/>)"))));
        Step();

        EXPECT_FALSE(b2Shape_IsValid(Record<CapsuleColliderComponent>("Bad").shape));
        EXPECT_EQ(Errors(Validate(), "Bad", "height", "below 0"), 1u);
    }

    TEST_F(PhysicsShapeTest, ABallRestsOnAPolygonAlsoWhenItIsOffsetAndScaled) {
        const String plain = Format(R"(<component type="Polygon2DColliderComponent">{}</component>)", kFlatPoints);
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ground", 40.0f, 40.0f, plain), Ball())));
        Step(kSettleSteps);
        ExpectBallOn(380.0f);

        // Half the points in a node that doubles them, with the offset doubled too
        const String moved =
            R"(<component type="Polygon2DColliderComponent"><offset x="0" y="-20"/><points><item x="-50" y="-10"/><item x="50" y="-10"/><item x="50" y="10"/><item x="-50" y="10"/></points></component>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ground", 40.0f, 40.0f, moved, R"(scaleX="2" scaleY="2")"), Ball())));
        Step(kSettleSteps);
        // The offset is scaled too: the middle is 40 above the node, the half height 20
        ExpectBallOn(340.0f);
    }

    TEST_F(PhysicsShapeTest, APolygonIsTheHullOfItsPointsAndAPointItDropsIsAWarning) {
        const String inside =
            R"(<component type="Polygon2DColliderComponent"><points><item x="-100" y="-20"/><item x="100" y="-20"/><item x="100" y="20"/><item x="-100" y="20"/><item x="0" y="0"/></points></component>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ground", 40.0f, 40.0f, inside), Ball())));
        Step(kSettleSteps);

        ExpectBallOn(380.0f);
        EXPECT_EQ(b2Shape_GetPolygon(Record<Polygon2DColliderComponent>("Ground").shape).count, 4);
        const ContentFindings findings = Validate();
        EXPECT_EQ(Warnings(findings, "Ground", "points", "leaves out 1 of 5"), 1u);
        EXPECT_EQ(Errors(findings, "Ground", "points", ""), 0u);
    }

    TEST_F(PhysicsShapeTest, APointSetThatMakesNoPolygonIsRefusedWithNoShape) {
        const auto polygon = [](StringView points) { return Format(R"(<component type="Polygon2DColliderComponent"><points>{}</points></component>)", points); };
        const String nine = polygon(
            R"(<item x="0" y="-40"/><item x="28" y="-28"/><item x="40" y="0"/><item x="28" y="28"/><item x="0" y="40"/><item x="-28" y="28"/><item x="-40" y="0"/><item x="-28" y="-28"/><item x="-10" y="-39"/>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", kWorld, StaticNode("Two", 40.0f, 40.0f, polygon(R"(<item x="0" y="0"/><item x="10" y="0"/>)")),
                                            StaticNode("Line", 40.0f, 40.0f, polygon(R"(<item x="0" y="0"/><item x="10" y="0"/><item x="20" y="0"/>)")), StaticNode("Nine", 40.0f, 40.0f, nine),
                                            StaticNode("None", 40.0f, 40.0f, polygon({})))));
        Step();

        EXPECT_EQ(Counters().shapeCount, 0);
        const ContentFindings findings = Validate();
        EXPECT_EQ(Errors(findings, "Two", "points", "holds 2, and a polygon takes 3 to 8"), 1u);
        EXPECT_EQ(Errors(findings, "Line", "points", "no convex area"), 1u);
        EXPECT_EQ(Errors(findings, "Nine", "points", "holds 9"), 1u);
        EXPECT_EQ(Errors(findings, "None", "points", "holds 0"), 1u);
    }

    TEST_F(PhysicsShapeTest, ABallRestsOnTheSolidSideOfAChainAndFallsThroughTheOpenOne) {
        const auto ground = [](StringView points) { return Format(R"(<component type="Chain2DColliderComponent"><points>{}</points></component>)", points); };
        constexpr StringView kLeftToRight = R"(<item x="-300" y="0"/><item x="0" y="0"/><item x="300" y="0"/>)";
        constexpr StringView kRightToLeft = R"(<item x="300" y="0"/><item x="0" y="0"/><item x="-300" y="0"/>)";

        // Walking along it on the screen, the solid side is the left hand: above a line that goes to the right
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ground", 40.0f, 40.0f, ground(kLeftToRight)), Ball())));
        Step(kSettleSteps);
        ExpectBallOn(400.0f);
        EXPECT_TRUE(b2Chain_IsValid(Record<Chain2DColliderComponent>("Ground").chain));

        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ground", 40.0f, 40.0f, ground(kRightToLeft)), Ball())));
        Step(kSettleSteps);
        ExpectFallsThrough();
    }

    TEST_F(PhysicsShapeTest, AMirroredChainKeepsItsSolidSideAndAScaledOneItsPlace) {
        constexpr StringView kRamp = R"(<component type="Chain2DColliderComponent"><points><item x="-300" y="0"/><item x="0" y="0"/><item x="300" y="0"/></points></component>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ground", 40.0f, 40.0f, kRamp, R"(scaleX="-1")"), Ball())));
        Step(kSettleSteps);
        ExpectBallOn(400.0f);

        constexpr StringView kShort = R"(<component type="Chain2DColliderComponent"><offset x="0" y="-10"/><points><item x="-150" y="0"/><item x="150" y="0"/></points></component>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ground", 40.0f, 40.0f, kShort, R"(scaleX="2" scaleY="2")"), Ball())));
        Step(kSettleSteps);
        ExpectBallOn(380.0f);
    }

    TEST_F(PhysicsShapeTest, ALoopHoldsWhatIsOnTheLeftOfItsWalkAndTheOtherOrderTheOutside) {
        const auto ring = [](StringView points) { return Format(R"(<component type="Chain2DColliderComponent" loop="true"><points>{}</points></component>)", points); };
        // Down the left side, along the bottom to the right and up: on the screen the inside is on the left hand
        constexpr StringView kInside = R"(<item x="-100" y="-100"/><item x="-100" y="100"/><item x="100" y="100"/><item x="100" y="-100"/>)";
        constexpr StringView kOutside = R"(<item x="-100" y="-100"/><item x="100" y="-100"/><item x="100" y="100"/><item x="-100" y="100"/>)";
        const String inner = BallNode("Ball", 380.0f, 350.0f);

        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ring", 40.0f, 40.0f, ring(kInside)), inner)));
        Step(kSettleSteps);
        ExpectBallOn(500.0f);

        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ring", 40.0f, 40.0f, ring(kOutside)), inner)));
        Step(kSettleSteps);
        ExpectFallsThrough();
    }

    TEST_F(PhysicsShapeTest, AChainThatHasNoSolidGroundIsRefusedWithWhatIsWrong) {
        const auto chain = [](StringView attributes, StringView points) { return Format(R"(<component type="Chain2DColliderComponent" {}><points>{}</points></component>)", attributes, points); };
        constexpr StringView kTwo = R"(<item x="0" y="0"/><item x="100" y="0"/>)";
        const String dynamic = Format(R"(<node name="Falling"><components><component type="TransformComponent" x="0" y="0"/><component type="RectComponent" width="40" height="40"/>
            <component type="RigidBodyComponent"/>{}</components></node>)",
                                      chain({}, kTwo));
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}{}{}", kWorld, StaticNode("One", 40.0f, 40.0f, chain({}, R"(<item x="0" y="0"/>)")), StaticNode("TwoInALoop", 40.0f, 40.0f, chain(R"(loop="true")", kTwo)),
                        StaticNode("Together", 40.0f, 40.0f, chain({}, R"(<item x="0" y="0"/><item x="0" y="0"/><item x="100" y="0"/>)")), dynamic)));
        Step();

        const ContentFindings findings = Validate();
        EXPECT_EQ(Errors(findings, "One", "points", "takes at least 2"), 1u);
        EXPECT_EQ(Errors(findings, "TwoInALoop", "points", "a loop takes at least 3"), 1u);
        EXPECT_EQ(Errors(findings, "Together", "points", "two neighbours"), 1u);
        EXPECT_EQ(Errors(findings, "Falling", "", "a dynamic body cannot take it"), 1u);
        EXPECT_EQ(Errors(findings, "One", "points", "a 3D world cannot take"), 1u);
        EXPECT_FALSE(b2Chain_IsValid(Record<Chain2DColliderComponent>("One").chain));
        EXPECT_FALSE(b2Chain_IsValid(Record<Chain2DColliderComponent>("Falling").chain));
    }

    TEST_F(PhysicsShapeTest, ADensityOrASensorOnAChainIsAWarningAndTheChainStaysSolid) {
        constexpr StringView kSet = R"(<component type="Chain2DColliderComponent" density="3" sensor="true"><points><item x="-300" y="0"/><item x="300" y="0"/></points></component>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, StaticNode("Ground", 40.0f, 40.0f, kSet), Ball())));
        Step(kSettleSteps);

        ExpectBallOn(400.0f);
        const ContentFindings findings = Validate();
        EXPECT_EQ(Warnings(findings, "Ground", "density", "does not apply to a chain"), 1u);
        EXPECT_EQ(Warnings(findings, "Ground", "sensor", "does not apply to a chain"), 1u);
    }

    TEST_F(PhysicsShapeTest, ThePointListsOfAPolygonAndAChainSurviveASaveAndALoad) {
        constexpr StringView kContent =
            R"(<node name="Full"><components><component type="Polygon2DColliderComponent"><points><item x="-5" y="-6.5"/><item x="7" y="-6.5"/><item x="0" y="9"/></points></component>
            <component type="Chain2DColliderComponent" loop="true"><points><item x="1" y="2"/><item x="3" y="4"/><item x="5" y="1"/></points></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(kContent));
        const Vector<String> components = ComponentTexts(Node("Full"));
        ASSERT_EQ(components.size(), 2u);
        EXPECT_EQ(Component<Polygon2DColliderComponent>("Full").GetPoints().size(), 3u);
        EXPECT_EQ(Component<Chain2DColliderComponent>("Full").GetPoints().size(), 3u);
        EXPECT_TRUE(Component<Chain2DColliderComponent>("Full").IsLoop());

        XmlSerializer xml;
        _manager->Serialize(xml);
        const String saved = xml.SaveToString();
        BinarySerializer binary;
        Node("Full").Serialize(binary);
        const Vector<uint8_t> bytes = binary.GetData();

        ASSERT_NO_FATAL_FAILURE(LoadXml(saved));
        EXPECT_EQ(ComponentTexts(Node("Full")), components);
        EXPECT_EQ(Component<Polygon2DColliderComponent>("Full").GetPoints()[2].y, 9.0f);

        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromView(bytes.data(), bytes.size()));
        const IntrusivePtr<SceneNode> read = DeserializeNode(reader, "binary");
        EXPECT_EQ(ComponentTexts(Require(read)), components);
    }

    TEST_F(PhysicsShapeTest, AHullAndAMeshOfAModelAreThe3DShapesAndAre2DRefusedWithOneErrorEachAndNoShape) {
        const auto body = [](StringView name, StringView shape) { return StaticNode(name, 40.0f, 40.0f, shape); };
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld, body("Hull", R"(<component type="ConvexHullColliderComponent" model="models/none.glb"/>)"),
                                            body("Mesh", R"(<component type="MeshColliderComponent" model="models/none.glb"/>)"))));
        Step(2);

        EXPECT_EQ(Counters().shapeCount, 0);
        const ContentFindings findings = Validate();
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Hull", "", "a 3D shape: this scene has a 2D world"), 1u);
        EXPECT_EQ(CountFindings(findings, ContentSeverity::Error, "Mesh", "", "a 3D shape: this scene has a 2D world"), 1u);
    }

}  // namespace BECore::Tests
