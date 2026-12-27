// The Jolt shapes of the sphere, box and capsule colliders: their volume, mass and place in the body under offsets, turns and scales, and what is refused.

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
// clang-format on
#include <BECore/Logger/LogEvent.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Common/LogRecorder.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/Polygon2DColliderComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/Jolt/ColliderShapeBuilder3D.h>
#include <Physics/Jolt/JoltRuntime.h>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kDensity = 1000.0f;
        constexpr float kPi = std::numbers::pi_v<float>;
        constexpr float kRelative = 1.0e-4f;
        constexpr float kPlace = 1.0e-4f;
        constexpr StringView kQuarterAboutZ = R"(<rotation x="0" y="0" z="0.70710678" w="0.70710678"/>)";
        constexpr StringView kBody = R"(<component type="RigidBodyComponent"/>)";

        /// A node with the attributes @p transform of its transform (and @p rotation inside it), the components @p components and the nodes @p children
        String NodeXml(StringView name, StringView transform, StringView components, StringView children = {}, StringView rotation = {}) {
            const String below = children.empty() ? String() : Format("<children>{}</children>", children);
            return Format(R"(<node name="{}"><components><component type="TransformComponent" {}>{}</component>{}</components>{}</node>)", name, transform, rotation, components, below);
        }

        constexpr float SphereVolume(float radius) {
            return 4.0f / 3.0f * kPi * radius * radius * radius;
        }

        /// A capsule of @p height from end to end
        constexpr float CapsuleVolume(float radius, float height) {
            return SphereVolume(radius) + kPi * radius * radius * (height - 2.0f * radius);
        }

        struct Made {
            JPH::ShapeRefC shape;
            ComponentProblems problems;
            bool placed = false;
        };

        class PhysicsShape3DTest : public PhysicsScene3DTest {
        protected:
            void SetUp() override {
                PhysicsScene3DTest::SetUp();
                JoltRuntime::EnsureTypes();
            }

            /// What the collider of type @p T on the node @p name makes in the body above it
            template <typename T>
            Made Build(StringView name, float density = kDensity, float unitsPerMeter = 1.0f) const {
                Made made;
                const SceneNode& colliderNode = Node(name);
                const SceneNode& bodyNode = Require(FindBodyNode(colliderNode));
                const Optional<PhysicsFrame3D> above = ComposeAbove3D(bodyNode);
                T& collider = Component<T>(name);
                const Optional<ColliderPlacement3D> placement = above ? PlaceCollider3D(bodyNode, *above, colliderNode, collider.GetOffset(), unitsPerMeter) : Optional<ColliderPlacement3D>();
                if (!placement) {
                    return made;
                }
                made.placed = true;
                ColliderShapeBuilder3D builder(*placement, density, made.problems);
                collider.BuildShape(builder);
                made.shape = builder.GetShape();
                return made;
            }

            /// The box of the shape in the space of its body, for a body at the origin (Jolt takes the transform of the centre of mass); the shape is there
            static JPH::AABox BoundsOf(const Made& made) {
                return made.shape->GetWorldSpaceBounds(JPH::Mat44::sTranslation(made.shape->GetCenterOfMass()), JPH::Vec3::sReplicate(1.0f));
            }

            static float MassOf(const JPH::Shape& shape) {
                return shape.GetMassProperties().mMass;
            }

            static void ExpectBounds(const Made& made, const JPH::Vec3& centre, const JPH::Vec3& extent) {
                const JPH::AABox box = BoundsOf(made);
                EXPECT_NEAR(box.GetCenter().GetX(), centre.GetX(), kPlace);
                EXPECT_NEAR(box.GetCenter().GetY(), centre.GetY(), kPlace);
                EXPECT_NEAR(box.GetCenter().GetZ(), centre.GetZ(), kPlace);
                EXPECT_NEAR(box.GetExtent().GetX(), extent.GetX(), kPlace);
                EXPECT_NEAR(box.GetExtent().GetY(), extent.GetY(), kPlace);
                EXPECT_NEAR(box.GetExtent().GetZ(), extent.GetZ(), kPlace);
            }

            static size_t ErrorsOf(const Made& made, StringView field, StringView part) {
                size_t count = 0;
                for (const ComponentProblem& problem : made.problems.GetAll()) {
                    count += problem.severity == ContentSeverity::Error && problem.field == field && StringView(problem.message).find(part) != StringView::npos ? 1 : 0;
                }
                return count;
            }
        };

    }  // namespace

    TEST_F(PhysicsShape3DTest, TheVolumeAndTheMassOfASphereABoxAndACapsuleOnEachAxisAreThoseOfTheFormulas) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D,
                                            NodeXml("Ball", "", Format("{}<component type=\"SphereColliderComponent\" radius=\"0.5\"/>", kBody)) +
                                                NodeXml("Crate", "", Format("{}<component type=\"BoxColliderComponent\"><size x=\"1\" y=\"2\" z=\"3\"/></component>", kBody)))));
        const Made ball = Build<SphereColliderComponent>("Ball");
        ASSERT_TRUE(ball.shape != nullptr);
        EXPECT_TRUE(ball.problems.GetAll().empty());
        EXPECT_NEAR(ball.shape->GetVolume(), SphereVolume(0.5f), kRelative * SphereVolume(0.5f));
        EXPECT_NEAR(MassOf(*ball.shape), kDensity * SphereVolume(0.5f), kRelative * kDensity * SphereVolume(0.5f));

        const Made crate = Build<BoxColliderComponent>("Crate");
        ASSERT_TRUE(crate.shape != nullptr);
        EXPECT_NEAR(crate.shape->GetVolume(), 6.0f, kRelative * 6.0f);
        EXPECT_NEAR(MassOf(*crate.shape), 6.0f * kDensity, kRelative * 6.0f * kDensity);
        ExpectBounds(crate, JPH::Vec3::sZero(), JPH::Vec3(0.5f, 1.0f, 1.5f));

        // The capsule is 3 from end to end with a radius of 0.5: it reaches 1.5 along its axis and 0.5 across
        const JPH::Vec3 along[] = {JPH::Vec3(1.5f, 0.5f, 0.5f), JPH::Vec3(0.5f, 1.5f, 0.5f), JPH::Vec3(0.5f, 0.5f, 1.5f)};
        for (const char* axis : {"X", "Y", "Z"}) {
            ASSERT_NO_FATAL_FAILURE(
                Load(Format("{}{}", kWorld3D, NodeXml("Pill", "", Format("{}<component type=\"CapsuleColliderComponent\" axis=\"{}\" radius=\"0.5\" height=\"3\"/>", kBody, axis)))));
            const Made pill = Build<CapsuleColliderComponent>("Pill");
            ASSERT_TRUE(pill.shape != nullptr) << axis;
            EXPECT_NEAR(pill.shape->GetVolume(), CapsuleVolume(0.5f, 3.0f), kRelative * CapsuleVolume(0.5f, 3.0f)) << axis;
            EXPECT_NEAR(MassOf(*pill.shape), kDensity * CapsuleVolume(0.5f, 3.0f), kRelative * kDensity * CapsuleVolume(0.5f, 3.0f)) << axis;
            ExpectBounds(pill, JPH::Vec3::sZero(), along[axis[0] - 'X']);
        }
    }

    TEST_F(PhysicsShape3DTest, AnOffsetMovesTheCentreOfMassAndTheTurnOfTheNodeTurnsTheBox) {
        constexpr StringView kOffsetBall = R"(<component type="SphereColliderComponent" radius="0.5"><offset x="1" y="2" z="3"/></component>)";
        constexpr StringView kCrate = R"(<component type="BoxColliderComponent"><size x="1" y="2" z="3"/></component>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, NodeXml("Body", "", Format("{}{}", kBody, kOffsetBall), NodeXml("Crate", R"(x="4")", kCrate, {}, kQuarterAboutZ)))));
        const Made ball = Build<SphereColliderComponent>("Body");
        ASSERT_TRUE(ball.shape != nullptr);
        EXPECT_NEAR(ball.shape->GetCenterOfMass().GetX(), 1.0f, kPlace);
        EXPECT_NEAR(ball.shape->GetCenterOfMass().GetY(), 2.0f, kPlace);
        EXPECT_NEAR(ball.shape->GetCenterOfMass().GetZ(), 3.0f, kPlace);
        EXPECT_NEAR(MassOf(*ball.shape), kDensity * SphereVolume(0.5f), kRelative * kDensity * SphereVolume(0.5f));

        // A quarter turn about Z swaps the x and y sides of the box and leaves its z
        const Made crate = Build<BoxColliderComponent>("Crate");
        ASSERT_TRUE(crate.shape != nullptr);
        ExpectBounds(crate, JPH::Vec3(4.0f, 0.0f, 0.0f), JPH::Vec3(1.0f, 0.5f, 1.5f));
        EXPECT_NEAR(MassOf(*crate.shape), 6.0f * kDensity, kRelative * 6.0f * kDensity);
    }

    TEST_F(PhysicsShape3DTest, AnEvenScaleAboveAndBelowTheBodyScalesTheGeometryAndTheUnitsPerMetreDivideIt) {
        // 2 above the body, 1.5 on it and 2 on the part: a metre of the part is 6 of the sphere; the part stands 1 along x in the body
        constexpr StringView kPart = R"(<component type="SphereColliderComponent" radius="0.5"/>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D,
                                            NodeXml("Rig", R"(scaleX="2" scaleY="2" scaleZ="2")", {},
                                                    NodeXml("Body", R"(scaleX="1.5" scaleY="1.5" scaleZ="1.5")", kBody, NodeXml("Part", R"(x="1" scaleX="2" scaleY="2" scaleZ="2")", kPart))))));
        const Made metres = Build<SphereColliderComponent>("Part");
        ASSERT_TRUE(metres.shape != nullptr);
        ExpectBounds(metres, JPH::Vec3(3.0f, 0.0f, 0.0f), JPH::Vec3(3.0f, 3.0f, 3.0f));
        EXPECT_NEAR(MassOf(*metres.shape), kDensity * SphereVolume(3.0f), kRelative * kDensity * SphereVolume(3.0f));

        const Made halved = Build<SphereColliderComponent>("Part", kDensity, 2.0f);
        ASSERT_TRUE(halved.shape != nullptr);
        ExpectBounds(halved, JPH::Vec3(1.5f, 0.0f, 0.0f), JPH::Vec3(1.5f, 1.5f, 1.5f));
    }

    TEST_F(PhysicsShape3DTest, AScaleThatIsNotEvenAndPositiveBetweenTheColliderAndTheBodyGivesNoShape) {
        constexpr StringView kPart = R"(<component type="SphereColliderComponent" radius="0.5"/>)";
        for (const StringView scale : {StringView(R"(scaleX="2")"), StringView(R"(scaleX="-1" scaleY="-1" scaleZ="-1")"), StringView(R"(scaleX="0" scaleY="0" scaleZ="0")")}) {
            // On the collider's node, on a node between it and the body, and on the body's own node
            ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, NodeXml("Body", "", kBody, NodeXml("Part", scale, kPart)))));
            EXPECT_FALSE(Build<SphereColliderComponent>("Part").placed) << String(scale).c_str();
            ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, NodeXml("Body", "", kBody, NodeXml("Mid", scale, {}, NodeXml("Part", "", kPart))))));
            EXPECT_FALSE(Build<SphereColliderComponent>("Part").placed) << String(scale).c_str();
            ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, NodeXml("Body", scale, Format("{}{}", kBody, kPart)))));
            EXPECT_FALSE(Build<SphereColliderComponent>("Body").placed) << String(scale).c_str();
        }
    }

    TEST_F(PhysicsShape3DTest, ASizeOfZeroFitsTheRectOfTheNodeOrIsRefusedWithoutOne) {
        constexpr StringView kRect = R"(<component type="RectComponent" width="4" height="2"/>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, NodeXml("Ball", "", Format("{}{}<component type=\"SphereColliderComponent\"/>", kBody, kRect)),
                                            NodeXml("Crate", "", Format("{}{}<component type=\"BoxColliderComponent\"/>", kBody, kRect)),
                                            NodeXml("Pill", "", Format("{}{}<component type=\"CapsuleColliderComponent\" axis=\"X\"/>", kBody, kRect)))));
        const Made ball = Build<SphereColliderComponent>("Ball");
        ASSERT_TRUE(ball.shape != nullptr);
        EXPECT_NEAR(ball.shape->GetVolume(), SphereVolume(1.0f), kRelative * SphereVolume(1.0f));

        // x and y of the rect, and the smaller of the two for z
        const Made crate = Build<BoxColliderComponent>("Crate");
        ASSERT_TRUE(crate.shape != nullptr);
        ExpectBounds(crate, JPH::Vec3::sZero(), JPH::Vec3(2.0f, 1.0f, 1.0f));

        // A radius of half the smaller side and the side along x from end to end
        const Made pill = Build<CapsuleColliderComponent>("Pill");
        ASSERT_TRUE(pill.shape != nullptr);
        EXPECT_NEAR(pill.shape->GetVolume(), CapsuleVolume(1.0f, 4.0f), kRelative * CapsuleVolume(1.0f, 4.0f));
        ExpectBounds(pill, JPH::Vec3::sZero(), JPH::Vec3(2.0f, 1.0f, 1.0f));

        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}", kWorld3D, NodeXml("Ball", "", Format("{}<component type=\"SphereColliderComponent\"/>", kBody)),
                                            NodeXml("Crate", "", Format("{}<component type=\"BoxColliderComponent\"><size x=\"1\" y=\"1\"/></component>", kBody)),
                                            NodeXml("Pill", "", Format("{}<component type=\"CapsuleColliderComponent\" radius=\"0.5\"/>", kBody)))));
        const Made loneBall = Build<SphereColliderComponent>("Ball");
        EXPECT_TRUE(loneBall.shape == nullptr);
        EXPECT_EQ(ErrorsOf(loneBall, "radius", "fits the box"), 1u);
        EXPECT_EQ(loneBall.problems.GetAll().size(), 1u);
        // A z of 0 is fitted from the rect too
        const Made loneCrate = Build<BoxColliderComponent>("Crate");
        EXPECT_TRUE(loneCrate.shape == nullptr);
        EXPECT_EQ(ErrorsOf(loneCrate, "size", "fits the box"), 1u);
        EXPECT_EQ(Build<CapsuleColliderComponent>("Pill").shape, nullptr);
        EXPECT_EQ(ErrorsOf(Build<CapsuleColliderComponent>("Pill"), "height", "fits the box"), 1u);
    }

    TEST_F(PhysicsShape3DTest, SizesJoltCannotHoldAreRefusedWithOneErrorEach) {
        constexpr StringView kTiny = R"(<component type="SphereColliderComponent" radius="0.0001"/>)";
        constexpr StringView kHuge = R"(<component type="SphereColliderComponent" radius="1e9"/>)";
        constexpr StringView kNotANumber = R"(<component type="SphereColliderComponent" radius="nan"/>)";
        constexpr StringView kNegative = R"(<component type="SphereColliderComponent" radius="-1"/>)";
        constexpr StringView kFar = R"(<component type="SphereColliderComponent" radius="1"><offset x="2e5" y="0"/></component>)";
        constexpr StringView kThin = R"(<component type="BoxColliderComponent"><size x="1" y="1" z="0.0001"/></component>)";
        constexpr StringView kShortPill = R"(<component type="CapsuleColliderComponent" radius="0.0001" height="3"/>)";
        constexpr StringView kBackwards = R"(<component type="CapsuleColliderComponent" radius="1" height="-3"/>)";
        struct Case {
            StringView component;
            StringView field;
            StringView part;
        };
        const Case cases[] = {{kTiny, "radius", "least"},  {kHuge, "radius", "farther"}, {kNotANumber, "radius", "not a number"}, {kNegative, "radius", "least"},
                              {kFar, "radius", "farther"}, {kThin, "size", "least"},     {kShortPill, "radius", "least"},         {kBackwards, "height", "below 0"}};
        for (const Case& test : cases) {
            ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, NodeXml("Body", "", Format("{}{}", kBody, test.component)))));
            const Made made = test.component.find("Sphere") != StringView::npos    ? Build<SphereColliderComponent>("Body")
                              : test.component.find("Capsule") != StringView::npos ? Build<CapsuleColliderComponent>("Body")
                                                                                   : Build<BoxColliderComponent>("Body");
            EXPECT_TRUE(made.shape == nullptr) << String(test.component).c_str();
            EXPECT_EQ(ErrorsOf(made, test.field, test.part), 1u) << String(test.component).c_str();
            EXPECT_EQ(made.problems.GetAll().size(), 1u) << String(test.component).c_str();
        }
    }

    TEST_F(PhysicsShape3DTest, ASecondBadWriteOfAColliderIsLoggedAgain) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, NodeXml("Body", "", Format("{}{}", kBody, R"(<component type="SphereColliderComponent" radius="1"/>)")))));
        Step();
        SphereColliderComponent& collider = Component<SphereColliderComponent>("Body");
        LogRecorder log;

        for (const float radius : {-1.0f, -2.0f}) {
            collider.SetRadius(radius);
            Step();
        }
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Body", "radius"}), 2u);
    }

    TEST_F(PhysicsShape3DTest, ACapsuleThatLeavesNoSegmentIsASphereAndAShapeOnTheOriginIsNotWrapped) {
        constexpr StringView kRound = R"(<component type="CapsuleColliderComponent" radius="0.5" height="1"/>)";
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}", kWorld3D, NodeXml("Body", "", Format("{}{}", kBody, kRound), NodeXml("Off", R"(x="1")", R"(<component type="SphereColliderComponent" radius="1"/>)")))));
        const Made round = Build<CapsuleColliderComponent>("Body");
        ASSERT_TRUE(round.shape != nullptr);
        EXPECT_EQ(round.shape->GetSubType(), JPH::EShapeSubType::Sphere);
        EXPECT_NEAR(round.shape->GetVolume(), SphereVolume(0.5f), kRelative * SphereVolume(0.5f));

        const Made moved = Build<SphereColliderComponent>("Off");
        ASSERT_TRUE(moved.shape != nullptr);
        EXPECT_EQ(moved.shape->GetSubType(), JPH::EShapeSubType::RotatedTranslated);
    }

    TEST_F(PhysicsShape3DTest, TheShapesOfOneBodyAddTheirMassesInACompoundAndOneShapeStaysAlone) {
        constexpr StringView kBall = R"(<component type="SphereColliderComponent" radius="0.5"/>)";
        constexpr StringView kCrate = R"(<component type="BoxColliderComponent"><size x="1" y="1" z="1"/></component>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, NodeXml("Body", "", kBody, NodeXml("Ball", "", kBall) + NodeXml("Crate", R"(x="3")", kCrate)))));
        const Made ball = Build<SphereColliderComponent>("Ball", 1000.0f);
        const Made crate = Build<BoxColliderComponent>("Crate", 500.0f);
        ASSERT_TRUE(ball.shape != nullptr);
        ASSERT_TRUE(crate.shape != nullptr);

        const JPH::ShapeRefC alone = CombineShapes3D(Span<const JPH::ShapeRefC>(&ball.shape, 1));
        EXPECT_TRUE(alone == ball.shape);
        EXPECT_TRUE(CombineShapes3D({}) == nullptr);

        const JPH::ShapeRefC both[] = {ball.shape, crate.shape};
        const JPH::ShapeRefC compound = CombineShapes3D(both);
        ASSERT_TRUE(compound != nullptr);
        EXPECT_EQ(compound->GetSubType(), JPH::EShapeSubType::MutableCompound);
        const float ballMass = 1000.0f * SphereVolume(0.5f);
        const float crateMass = 500.0f;
        EXPECT_NEAR(MassOf(*compound), ballMass + crateMass, kRelative * (ballMass + crateMass));
        // The centre of mass is that of the two weighted by their masses
        EXPECT_NEAR(compound->GetCenterOfMass().GetX(), 3.0f * crateMass / (ballMass + crateMass), kPlace);
    }

    TEST_F(PhysicsShape3DTest, AShapeOfA2DColliderIsNoneAndTheCompareOfPlacementsSeesAMoveAndAWrite) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}", kWorld3D,
                        NodeXml("Body", "", Format("{}{}", kBody, R"(<component type="BoxColliderComponent"><size x="1" y="1" z="1"/></component>)"),
                                NodeXml("Hull", "", R"(<component type="Polygon2DColliderComponent"><points><item x="-1" y="-1"/><item x="1" y="-1"/><item x="0" y="1"/></points></component>)")))));
        const Made hull = Build<Polygon2DColliderComponent>("Hull");
        EXPECT_TRUE(hull.placed);
        EXPECT_TRUE(hull.shape == nullptr);
        EXPECT_TRUE(hull.problems.GetAll().empty());

        const SceneNode& bodyNode = Node("Body");
        const auto place = [&] { return Require(PlaceCollider3D(bodyNode, Require(ComposeAbove3D(bodyNode)), Node("Hull"), {}, 1.0f)); };
        const ColliderPlacement3D before = place();
        EXPECT_TRUE(before == place());
        Require(Node("Hull").FindTransform()).SetPosition({0.0f, 1.0f, 0.0f});
        EXPECT_FALSE(before == place());
        Require(Node("Hull").FindTransform()).SetPosition({});
        EXPECT_TRUE(before == place());
        Require(bodyNode.FindTransform()).SetScale({2.0f, 2.0f, 2.0f});
        EXPECT_FALSE(before == place());
    }

}  // namespace BECore::Tests
