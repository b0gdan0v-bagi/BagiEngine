// Where the grips of a collider are and what a drag of one makes of its sizes (Physics/ColliderHandles.h).

#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <Common/AllocCheck.h>
#include <Physics/ColliderHandles.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/Chain2DColliderComponent.h>
#include <Physics/Components/Polygon2DColliderComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        /// How far a point may be from where it is expected, in scene units
        constexpr float kTolerance = 0.05f;

        constexpr StringView kStaticBody = R"(<component type="RigidBodyComponent" bodyType="Static"/>)";
        constexpr StringView kBox = R"(<component type="BoxColliderComponent"/>)";

        /// A node of 40 by 20 at (100, 200), so its pivot and middle are at (120, 210), with @p transform as further attributes of its transform
        String ShapeNode(StringView name, StringView collider, StringView transform = {}, StringView body = kStaticBody, StringView children = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="100" y="200" {}/><component type="RectComponent" width="40" height="20"/>{}{}</components>
                <children>{}</children></node>)",
                          name, transform, body, collider, children);
        }

        class PhysicsColliderHandlesTest : public PhysicsSceneTest {
        protected:
            void Turn(StringView node, float degrees) {
                Require(Node(node).FindTransform()).SetRotationDegrees(degrees);
            }

            template <typename T>
            ColliderOutline Outline(StringView node) const {
                const Optional<ColliderOutline> outline = OutlineCollider(Component<T>(node));
                EXPECT_TRUE(outline.has_value()) << String(node).c_str();
                return outline.value_or(ColliderOutline{});
            }

            static Vec2 HandleAt(const ColliderOutline& outline, ColliderHandleId id) {
                for (const ColliderHandle& handle : outline.handles) {
                    if (handle.id == id) {
                        return handle.position;
                    }
                }
                ADD_FAILURE() << "no handle " << static_cast<int>(id.x) << ", " << static_cast<int>(id.y);
                return {};
            }

            template <typename T>
            ColliderDimensions Drag(StringView node, ColliderHandleId id, Vec2 point, const ColliderDragOptions& options = {}) const {
                const T& collider = Component<T>(node);
                const ColliderDimensions from = Require(ReadColliderDimensions(collider));
                const Optional<ColliderDimensions> dragged = DragColliderHandle(collider, from, id, point, options);
                EXPECT_TRUE(dragged.has_value()) << String(node).c_str();
                return dragged.value_or(from);
            }

            /// Drags the handle @p id to where it would be a quarter farther from the centre of the shape, writes that and expects the handle there
            template <typename T>
            void ExpectRoundTrip(StringView node, ColliderHandleId id) {
                const ColliderOutline before = Outline<T>(node);
                const Vec2 center = CenterOf(before);
                const Vec2 target = center + (HandleAt(before, id) - center) * 1.25f;
                const ColliderDimensions from = Require(ReadColliderDimensions(Component<T>(node)));
                WriteColliderDimensions(Component<T>(node), Drag<T>(node, id, target));
                const Vec2 reached = HandleAt(Outline<T>(node), id);
                EXPECT_NEAR(reached.x, target.x, kTolerance) << String(node).c_str() << " handle " << static_cast<int>(id.x) << ", " << static_cast<int>(id.y);
                EXPECT_NEAR(reached.y, target.y, kTolerance) << String(node).c_str() << " handle " << static_cast<int>(id.x) << ", " << static_cast<int>(id.y);
                WriteColliderDimensions(Component<T>(node), from);
            }

            static Vec2 CenterOf(const ColliderOutline& outline) {
                if (outline.kind == ColliderOutlineKind::Box) {
                    return (outline.corners[0] + outline.corners[2]) * 0.5f;
                }
                return (outline.center1 + outline.center2) * 0.5f;
            }

            template <typename T>
            void ExpectAllRoundTrips(StringView node) {
                for (const ColliderHandle& handle : Outline<T>(node).handles) {
                    ExpectRoundTrip<T>(node, handle.id);
                }
            }

            static void ExpectPoint(Vec2 point, float x, float y) {
                EXPECT_NEAR(point.x, x, kTolerance);
                EXPECT_NEAR(point.y, y, kTolerance);
            }

            /// Every corner of the box shape the built world holds for @p node is a corner of the outline
            void ExpectCornersOfTheWorld(StringView node, StringView bodyNode) {
                const ColliderOutline outline = Outline<BoxColliderComponent>(node);
                const PhysicsWorld2DState& state = Physics().GetState();
                const b2ShapeId shape = state.colliders.Get(Component<BoxColliderComponent>(node)).shape;
                ASSERT_TRUE(b2Shape_IsValid(shape));
                const b2Transform pose = b2Body_GetTransform(state.bodies.Get(Component<RigidBodyComponent>(bodyNode)).body);
                const b2Polygon polygon = b2Shape_GetPolygon(shape);
                ASSERT_EQ(polygon.count, 4);
                for (int i = 0; i < polygon.count; ++i) {
                    const b2Vec2 vertex = b2MulSV(state.unitsPerMeter, b2TransformPoint(pose, polygon.vertices[i]));
                    EXPECT_TRUE(eastl::any_of(outline.corners.begin(), outline.corners.end(),
                                              [vertex](Vec2 corner) { return std::abs(corner.x - vertex.x) < kTolerance && std::abs(corner.y - vertex.y) < kTolerance; }))
                        << "vertex " << vertex.x << ", " << vertex.y;
                }
            }
        };

    }  // namespace

    TEST_F(PhysicsColliderHandlesTest, ABoxThatFitsItsNodeHasItsHandlesOnTheNodesBox) {
        ASSERT_NO_FATAL_FAILURE(Load(ShapeNode("Box", kBox)));
        const ColliderOutline outline = Outline<BoxColliderComponent>("Box");
        EXPECT_EQ(outline.kind, ColliderOutlineKind::Box);
        ASSERT_EQ(outline.handles.size(), 8u);
        ExpectPoint(HandleAt(outline, {-1, -1}), 100.0f, 200.0f);
        ExpectPoint(HandleAt(outline, {1, 1}), 140.0f, 220.0f);
        ExpectPoint(HandleAt(outline, {1, 0}), 140.0f, 210.0f);
        ExpectPoint(HandleAt(outline, {0, -1}), 120.0f, 200.0f);
        ExpectAllRoundTrips<BoxColliderComponent>("Box");
    }

    TEST_F(PhysicsColliderHandlesTest, ASideDragsOneSideOfABoxAndLeavesTheOtherFitted) {
        ASSERT_NO_FATAL_FAILURE(Load(ShapeNode("Box", kBox)));
        // The centre is at (120, 210); how far off the axis the point is does not matter
        const ColliderDimensions wider = Drag<BoxColliderComponent>("Box", {-1, 0}, {90.0f, 500.0f});
        EXPECT_NEAR(wider.size.x, 60.0f, kTolerance);
        EXPECT_EQ(wider.size.y, 0.0f);

        const ColliderDimensions taller = Drag<BoxColliderComponent>("Box", {0, 1}, {-70.0f, 235.0f});
        EXPECT_EQ(taller.size.x, 0.0f);
        EXPECT_NEAR(taller.size.y, 50.0f, kTolerance);
    }

    TEST_F(PhysicsColliderHandlesTest, ACornerMayKeepTheAspectAndADraggedLengthSnaps) {
        ASSERT_NO_FATAL_FAILURE(Load(ShapeNode("Box", kBox)));
        const ColliderDimensions free = Drag<BoxColliderComponent>("Box", {1, 1}, {150.0f, 235.0f});
        EXPECT_NEAR(free.size.x, 60.0f, kTolerance);
        EXPECT_NEAR(free.size.y, 50.0f, kTolerance);

        const ColliderDimensions kept = Drag<BoxColliderComponent>("Box", {1, 1}, {150.0f, 235.0f}, {.keepAspect = true});
        EXPECT_NEAR(kept.size.x, 100.0f, kTolerance);
        EXPECT_NEAR(kept.size.y, 50.0f, kTolerance);

        const ColliderDimensions snapped = Drag<BoxColliderComponent>("Box", {1, 1}, {147.0f, 223.0f}, {.snapStep = 8.0f});
        EXPECT_EQ(snapped.size.x, 56.0f);
        EXPECT_EQ(snapped.size.y, 24.0f);

        const ColliderDimensions both = Drag<BoxColliderComponent>("Box", {1, 1}, {147.0f, 223.0f}, {.snapStep = 8.0f, .keepAspect = true});
        EXPECT_EQ(both.size.x, 56.0f);
        EXPECT_EQ(both.size.y, 28.0f);
    }

    TEST_F(PhysicsColliderHandlesTest, ADragToTheCentreOrPastItStopsAtASizeThatStillHasAShape) {
        const String nodes = Format("{}{}{}", ShapeNode("Box", kBox), ShapeNode("Ball", kRound), ShapeNode("Pill", R"(<component type="CapsuleColliderComponent" axis="X"/>)"));
        ASSERT_NO_FATAL_FAILURE(Load(nodes));
        const ColliderDimensions box = Drag<BoxColliderComponent>("Box", {1, 1}, {0.0f, 0.0f}, {.snapStep = 8.0f});
        EXPECT_GT(box.size.x, 0.0f);
        EXPECT_GT(box.size.y, 0.0f);
        const ColliderDimensions kept = Drag<BoxColliderComponent>("Box", {1, 1}, {0.0f, 0.0f}, {.keepAspect = true});
        EXPECT_GT(kept.size.y, 0.0f);
        const ColliderDimensions ball = Drag<SphereColliderComponent>("Ball", {1, 0}, {120.0f, 210.0f});
        EXPECT_GT(ball.radius, 0.0f);
        const ColliderDimensions height = Drag<CapsuleColliderComponent>("Pill", {1, 0}, {0.0f, 210.0f});
        EXPECT_GT(height.height, 0.0f);
        const ColliderDimensions radius = Drag<CapsuleColliderComponent>("Pill", {0, 1}, {120.0f, 0.0f});
        EXPECT_GT(radius.radius, 0.0f);

        WriteColliderDimensions(Component<BoxColliderComponent>("Box"), box);
        WriteColliderDimensions(Component<SphereColliderComponent>("Ball"), ball);
        EXPECT_TRUE(OutlineCollider(Component<BoxColliderComponent>("Box")).has_value());
        EXPECT_TRUE(OutlineCollider(Component<SphereColliderComponent>("Ball")).has_value());
    }

    TEST_F(PhysicsColliderHandlesTest, TheHandlesFollowATurnedAScaledAndAMirroredNode) {
        const String nodes = Format("{}{}{}", ShapeNode("Turned", kBox), ShapeNode("Scaled", kBox, R"(scaleX="3" scaleY="2")"),
                                    ShapeNode("Mirrored", R"(<component type="BoxColliderComponent"><offset x="5" y="0"/></component>)", R"(scaleX="-2" scaleY="1")"));
        ASSERT_NO_FATAL_FAILURE(Load(nodes));
        Turn("Turned", 90.0f);
        ExpectPoint(HandleAt(Outline<BoxColliderComponent>("Turned"), {1, 1}), 110.0f, 230.0f);
        ExpectPoint(HandleAt(Outline<BoxColliderComponent>("Scaled"), {1, 1}), 180.0f, 230.0f);
        ExpectPoint(HandleAt(Outline<BoxColliderComponent>("Mirrored"), {1, 1}), 70.0f, 220.0f);
        for (const StringView node : {StringView("Turned"), StringView("Scaled"), StringView("Mirrored")}) {
            ExpectAllRoundTrips<BoxColliderComponent>(node);
        }
    }

    TEST_F(PhysicsColliderHandlesTest, ATurnedBoxUnderAnUnevenBodyScaleHasTheParallelogramOfTheWorld) {
        const StringView child = R"(<node name="Part"><components><component type="TransformComponent" x="10" y="5"/><component type="RectComponent" width="20" height="10"/>
            <component type="BoxColliderComponent"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, ShapeNode("Hull", {}, R"(scaleX="3" scaleY="1")", kStaticBody, child))));
        Turn("Hull", 20.0f);
        Turn("Part", 30.0f);
        Step();
        ExpectCornersOfTheWorld("Part", "Hull");
        const ColliderOutline outline = Outline<BoxColliderComponent>("Part");
        const Vec2 top = outline.corners[1] - outline.corners[0];
        const Vec2 left = outline.corners[3] - outline.corners[0];
        EXPECT_GT(std::abs(top.x * left.x + top.y * left.y), 1.0f);
        ExpectAllRoundTrips<BoxColliderComponent>("Part");
    }

    TEST_F(PhysicsColliderHandlesTest, ASphereStaysRoundAsLargeAsTheLargerStretch) {
        ASSERT_NO_FATAL_FAILURE(Load(ShapeNode("Ball", kRound, R"(scaleX="3" scaleY="2")")));
        // Half the smaller side of 40 by 20, times 3
        const ColliderOutline outline = Outline<SphereColliderComponent>("Ball");
        EXPECT_EQ(outline.kind, ColliderOutlineKind::Circle);
        EXPECT_NEAR(outline.radius, 30.0f, kTolerance);
        ExpectPoint(outline.center1, 120.0f, 210.0f);
        ASSERT_EQ(outline.handles.size(), 4u);
        ExpectPoint(HandleAt(outline, {1, 0}), 150.0f, 210.0f);
        ExpectPoint(HandleAt(outline, {0, -1}), 120.0f, 180.0f);
        EXPECT_NEAR(Drag<SphereColliderComponent>("Ball", {1, 0}, {120.0f, 270.0f}).radius, 20.0f, kTolerance);
        ExpectAllRoundTrips<SphereColliderComponent>("Ball");
    }

    TEST_F(PhysicsColliderHandlesTest, ACapsuleDragsItsHeightByTheEndsAndItsRadiusByTheSides) {
        const String nodes = Format("{}{}", ShapeNode("Lying", R"(<component type="CapsuleColliderComponent" axis="X"/>)"),
                                    ShapeNode("Standing", R"(<component type="CapsuleColliderComponent" radius="10" height="60"/>)", R"(scaleX="2" scaleY="3")"));
        ASSERT_NO_FATAL_FAILURE(Load(nodes));
        Turn("Standing", 45.0f);
        const ColliderOutline outline = Outline<CapsuleColliderComponent>("Lying");
        EXPECT_EQ(outline.kind, ColliderOutlineKind::Capsule);
        EXPECT_NEAR(outline.radius, 10.0f, kTolerance);
        ExpectPoint(HandleAt(outline, {1, 0}), 140.0f, 210.0f);
        ExpectPoint(HandleAt(outline, {0, 1}), 120.0f, 220.0f);

        const ColliderDimensions longer = Drag<CapsuleColliderComponent>("Lying", {1, 0}, {150.0f, 0.0f});
        EXPECT_NEAR(longer.height, 60.0f, kTolerance);
        EXPECT_EQ(longer.radius, 0.0f);
        const ColliderDimensions thicker = Drag<CapsuleColliderComponent>("Lying", {0, -1}, {500.0f, 195.0f});
        EXPECT_NEAR(thicker.radius, 15.0f, kTolerance);
        EXPECT_EQ(thicker.height, 0.0f);

        ExpectAllRoundTrips<CapsuleColliderComponent>("Lying");
        ExpectAllRoundTrips<CapsuleColliderComponent>("Standing");
    }

    TEST_F(PhysicsColliderHandlesTest, ACapsuleThatIsACircleKeepsItsHandles) {
        const String nodes =
            Format("{}{}", ShapeNode("Short", R"(<component type="CapsuleColliderComponent" radius="30"/>)"), ShapeNode("Deep", R"(<component type="CapsuleColliderComponent" axis="Z"/>)"));
        ASSERT_NO_FATAL_FAILURE(Load(nodes));
        const ColliderOutline circle = Outline<CapsuleColliderComponent>("Short");
        EXPECT_EQ(circle.kind, ColliderOutlineKind::Circle);
        ExpectPoint(HandleAt(circle, {0, 1}), 120.0f, 240.0f);
        EXPECT_NEAR(Drag<CapsuleColliderComponent>("Short", {0, 1}, {120.0f, 260.0f}).height, 100.0f, kTolerance);

        const ColliderDimensions deep = Drag<CapsuleColliderComponent>("Deep", {0, 1}, {120.0f, 235.0f});
        EXPECT_NEAR(deep.radius, 25.0f, kTolerance);
        EXPECT_EQ(deep.height, 0.0f);
    }

    TEST_F(PhysicsColliderHandlesTest, ACapsuleAlongZDragsItsRadiusByEveryHandle) {
        ASSERT_NO_FATAL_FAILURE(Load(ShapeNode("Deep", R"(<component type="CapsuleColliderComponent" axis="Z" height="77"/>)")));
        for (const ColliderHandle& handle : Outline<CapsuleColliderComponent>("Deep").handles) {
            const ColliderDimensions dragged = Drag<CapsuleColliderComponent>("Deep", handle.id, {145.0f, 210.0f});
            EXPECT_NEAR(dragged.radius, 25.0f, kTolerance);
            EXPECT_EQ(dragged.height, 77.0f);
        }
        ExpectAllRoundTrips<CapsuleColliderComponent>("Deep");
    }

    TEST_F(PhysicsColliderHandlesTest, AColliderOfAChildAndOneWithoutABodyArePlacedAlike) {
        const StringView child = R"(<node name="Part"><components><component type="TransformComponent" x="30" y="40"/><component type="RectComponent" width="10" height="10"/>
            <component type="BoxColliderComponent"/></components></node>)";
        const String nodes = Format("{}{}", ShapeNode("Compound", {}, R"(scaleX="2" scaleY="2")", kStaticBody, child), ShapeNode("Loose", kBox, {}, {}));
        ASSERT_NO_FATAL_FAILURE(Load(nodes));
        ExpectPoint(HandleAt(Outline<BoxColliderComponent>("Part"), {-1, -1}), 140.0f, 270.0f);
        ExpectPoint(HandleAt(Outline<BoxColliderComponent>("Part"), {1, 1}), 160.0f, 290.0f);
        ExpectPoint(HandleAt(Outline<BoxColliderComponent>("Loose"), {1, 1}), 140.0f, 220.0f);
        ExpectAllRoundTrips<BoxColliderComponent>("Part");
    }

    TEST_F(PhysicsColliderHandlesTest, StoredSizesComeBackAsTheyWere) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", ShapeNode("Box", R"(<component type="BoxColliderComponent"><size x="0" y="0.1" z="7"/></component>)"),
                                            ShapeNode("Pill", R"(<component type="CapsuleColliderComponent"/>)"))));
        BoxColliderComponent& box = Component<BoxColliderComponent>("Box");
        const ColliderDimensions boxBefore = Require(ReadColliderDimensions(box));
        const ColliderDimensions boxDragged = Drag<BoxColliderComponent>("Box", {1, 1}, {170.0f, 260.0f});
        EXPECT_EQ(boxDragged.size.z, 7.0f);
        WriteColliderDimensions(box, boxDragged);
        EXPECT_EQ(box.GetSize().x, boxDragged.size.x);
        WriteColliderDimensions(box, boxBefore);
        EXPECT_EQ(box.GetSize().x, 0.0f);
        EXPECT_EQ(box.GetSize().y, 0.1f);
        EXPECT_EQ(box.GetSize().z, 7.0f);

        CapsuleColliderComponent& pill = Component<CapsuleColliderComponent>("Pill");
        const ColliderDimensions pillBefore = Require(ReadColliderDimensions(pill));
        WriteColliderDimensions(pill, {.size = {}, .radius = 4.0f, .height = 30.0f});
        EXPECT_EQ(pill.GetRadius(), 4.0f);
        EXPECT_EQ(pill.GetHeight(), 30.0f);
        WriteColliderDimensions(pill, pillBefore);
        EXPECT_EQ(pill.GetRadius(), 0.0f);
        EXPECT_EQ(pill.GetHeight(), 0.0f);
    }

    TEST_F(PhysicsColliderHandlesTest, NothingIsGivenWithoutHandlesOrWithoutAShape) {
        const String nodes = Format(
            "{}{}{}{}{}{}", ShapeNode("Polygon", R"(<component type="Polygon2DColliderComponent"><points><item x="0" y="0"/><item x="10" y="0"/><item x="0" y="10"/></points></component>)"),
            ShapeNode("Chain", R"(<component type="Chain2DColliderComponent"><points><item x="0" y="0"/><item x="10" y="0"/></points></component>)"), ShapeNode("Flat", kBox, R"(scaleX="0")"),
            ShapeNode("Negative", R"(<component type="SphereColliderComponent" radius="-5"/>)"),
            ShapeNode("Unfitted", {}, {}, kStaticBody, R"(<node name="NoRect"><components><component type="TransformComponent"/><component type="SphereColliderComponent"/></components></node>)"),
            ShapeNode("Uneven", {}, {}, kStaticBody,
                      R"(<node name="Stretched"><components><component type="TransformComponent"/></components><children><node name="Below">
                                                  <components><component type="TransformComponent"/><component type="RectComponent" width="10" height="10"/><component type="SphereColliderComponent"/></components></node></children></node>)"));
        ASSERT_NO_FATAL_FAILURE(Load(nodes));
        Require(Node("Stretched").FindTransform()).SetScale2D({2.0f, 1.0f});

        EXPECT_FALSE(ReadColliderDimensions(Component<Polygon2DColliderComponent>("Polygon")).has_value());
        EXPECT_FALSE(OutlineCollider(Component<Polygon2DColliderComponent>("Polygon")).has_value());
        EXPECT_FALSE(OutlineCollider(Component<Chain2DColliderComponent>("Chain")).has_value());
        EXPECT_FALSE(DragColliderHandle(Component<Chain2DColliderComponent>("Chain"), {}, {1, 0}, {}).has_value());
        EXPECT_FALSE(OutlineCollider(Component<BoxColliderComponent>("Flat")).has_value());
        EXPECT_FALSE(DragColliderHandle(Component<BoxColliderComponent>("Flat"), {}, {1, 0}, {}).has_value());
        EXPECT_FALSE(OutlineCollider(Component<SphereColliderComponent>("Negative")).has_value());
        EXPECT_FALSE(OutlineCollider(Component<SphereColliderComponent>("NoRect")).has_value());
        EXPECT_FALSE(OutlineCollider(Component<SphereColliderComponent>("Below")).has_value());
        // A sphere has no corner, and a point that is not one drags nothing
        EXPECT_FALSE(DragColliderHandle(Component<SphereColliderComponent>("Negative"), {}, {1, 1}, {}).has_value());
        EXPECT_FALSE(DragColliderHandle(Component<SphereColliderComponent>("Negative"), {}, {1, 0}, {std::numeric_limits<float>::quiet_NaN(), 0.0f}).has_value());
    }

    TEST_F(PhysicsColliderHandlesTest, AskingForAnOutlineAllocatesNothingARefusedShapeIncluded) {
        const String nodes = Format("{}{}{}", ShapeNode("Box", kBox), ShapeNode("Negative", R"(<component type="SphereColliderComponent" radius="-5"/>)"),
                                    ShapeNode("Thin", R"(<component type="BoxColliderComponent"><size x="0.001" y="10"/></component>)"));
        ASSERT_NO_FATAL_FAILURE(Load(nodes));
        const BoxColliderComponent& box = Component<BoxColliderComponent>("Box");
        const SphereColliderComponent& negative = Component<SphereColliderComponent>("Negative");
        const BoxColliderComponent& thin = Component<BoxColliderComponent>("Thin");
        ExpectNoAllocations([&] {
            EXPECT_TRUE(OutlineCollider(box).has_value());
            EXPECT_FALSE(OutlineCollider(negative).has_value());
            EXPECT_FALSE(OutlineCollider(thin).has_value());
        });
    }

    TEST_F(PhysicsColliderHandlesTest, AWorldWithAValueOutOfRangeAllocatesNothingForAnOutline) {
        constexpr StringView kNoUnits = R"(<node name="World"><components><component type="PhysicsWorld2DComponent" unitsPerMeter="0" subSteps="0"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kNoUnits, ShapeNode("Box", kBox))));
        const BoxColliderComponent& box = Component<BoxColliderComponent>("Box");
        ExpectNoAllocations([&] { EXPECT_TRUE(OutlineCollider(box).has_value()); });
    }

    TEST_F(PhysicsColliderHandlesTest, ABuiltWorldTakesTheNewSizeAtTheNextStep) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld, ShapeNode("Box", kBox))));
        Step();
        ExpectCornersOfTheWorld("Box", "Box");
        BoxColliderComponent& box = Component<BoxColliderComponent>("Box");
        WriteColliderDimensions(box, Drag<BoxColliderComponent>("Box", {1, 1}, {180.0f, 240.0f}));
        Step();
        ExpectCornersOfTheWorld("Box", "Box");
        const b2Polygon polygon = b2Shape_GetPolygon(Physics().GetState().colliders.Get(box).shape);
        float widest = 0.0f;
        for (int i = 0; i < polygon.count; ++i) {
            widest = eastl::max(widest, polygon.vertices[i].x * Physics().GetState().unitsPerMeter);
        }
        EXPECT_NEAR(widest, 60.0f, kTolerance);
    }

}  // namespace BECore::Tests
