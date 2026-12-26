// The queries of a 3D physics world: what a ray, a moved shape and a placed shape meet, in which order, what a filter leaves out, and that a warm query allocates nothing

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kExact = 1.0e-3f;  // of a distance or a coordinate, in scene units
        constexpr StringView kStatic = R"(bodyType="Static")";
        constexpr StringView kQuarterAboutZ = R"(<rotation x="0" y="0" z="0.70710678" w="0.70710678"/>)";
        const Vec3 kAbove{0.0f, 10.0f, 0.0f};  // the ends of a ray down the Y axis
        const Vec3 kBelow{0.0f, -10.0f, 0.0f};

        /// A static ball of radius 0.5 at (@p x, @p y, 0), with the attributes @p collider and the content @p inside of its shape
        String Marker(StringView name, float x, float y, StringView collider = {}, StringView inside = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RigidBodyComponent" bodyType="Static"/>
                <component type="SphereColliderComponent" radius="0.5" {}>{}</component></components></node>)",
                          name, x, y, collider, inside);
        }

        /// A static body whose two balls are colliders of child nodes: "Left" at x = -2 and "Right" at x = 2, both at y = 3
        constexpr StringView kRig = R"(<node name="Rig"><components><component type="TransformComponent" y="3"/><component type="RigidBodyComponent" bodyType="Static"/></components><children>
            <node name="Left"><components><component type="TransformComponent" x="-2"/><component type="SphereColliderComponent" radius="0.5"/></components></node>
            <node name="Right"><components><component type="TransformComponent" x="2"/><component type="SphereColliderComponent" radius="0.5"/></components></node>
            </children></node>)";
        const Vec3 kRigLeftEnd{-10.0f, 3.0f, 0.0f};  // the ends of a ray through both balls of kRig
        const Vec3 kRigRightEnd{10.0f, 3.0f, 0.0f};

        Vector<String> NamesOf(const Vector<PhysicsQueryHit>& hits) {
            Vector<String> names;
            for (const PhysicsQueryHit& hit : hits) {
                names.push_back(String(hit.node->GetName().CStr()));
            }
            return names;
        }

        PhysicsQueryFilter OnLayers(Span<const PoolString> layers) {
            PhysicsQueryFilter filter;
            filter.layers.assign(layers.begin(), layers.end());
            return filter;
        }

        PhysicsQueryFilter Ignoring(const SceneNode& body) {
            PhysicsQueryFilter filter;
            filter.ignoreBody = &body;
            return filter;
        }

        class PhysicsQuery3DTest : public PhysicsModelScene3DTest {
        protected:
            void LoadStepped(StringView nodes) {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, nodes)));
                Step();
            }

            Vector<String> RayNames(const Vec3& from, const Vec3& to, const PhysicsQueryFilter& filter = {}) const {
                Vector<PhysicsQueryHit> hits;
                Physics3D().RayCastAll(from, to, filter, hits);
                return NamesOf(hits);
            }

            Vector<String> OverlapNames(const PhysicsQueryShape& shape, const Vec3& center, const PhysicsQueryFilter& filter = {}) const {
                Vector<PhysicsQueryHit> hits;
                Physics3D().Overlap(shape, center, filter, hits);
                return NamesOf(hits);
            }
        };

    }  // namespace

    TEST_F(PhysicsQuery3DTest, NothingIsMetBeforeTheFirstStepOrWithoutAWorld) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, ContactFloor3D())));
        Vector<PhysicsQueryHit> hits(3);
        Physics3D().RayCastAll(kAbove, kBelow, {}, hits);
        EXPECT_TRUE(hits.empty());
        EXPECT_FALSE(Physics3D().RayCast(kAbove, kBelow));

        Step();
        EXPECT_TRUE(Physics3D().RayCast(kAbove, kBelow));

        Node("World3D").RemoveComponent("PhysicsWorld3DComponent"_intern);
        EXPECT_FALSE(Physics3D().RayCast(kAbove, kBelow));
    }

    TEST_F(PhysicsQuery3DTest, ARayGivesTheNearestHitOrEveryHitNearestFirst) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format("{}{}{}", ContactFloor3D(), Marker("Low", 0.0f, 2.0f), Marker("High", 0.0f, 5.0f))));

        const PhysicsQueryHit hit = Require(Physics3D().RayCast(kAbove, kBelow));
        EXPECT_EQ(hit.collider, &Component<SphereColliderComponent>("High"));
        EXPECT_EQ(hit.node, &Node("High"));
        EXPECT_EQ(hit.bodyNode, &Node("High"));
        EXPECT_NEAR(hit.distance, 4.5f, kExact);
        EXPECT_NEAR(hit.point.y, 5.5f, kExact);
        EXPECT_NEAR(hit.normal.y, 1.0f, kExact);

        Vector<PhysicsQueryHit> hits;
        Physics3D().RayCastAll(kAbove, kBelow, {}, hits);
        ASSERT_EQ(NamesOf(hits), (Vector<String>{"High", "Low", "Floor"}));
        EXPECT_NEAR(hits[1].distance, 7.5f, kExact);
        EXPECT_NEAR(hits[2].distance, 10.0f, kExact);
        // The segment ends before the floor
        EXPECT_EQ(RayNames(kAbove, {0.0f, 1.0f, 0.0f}), (Vector<String>{"High", "Low"}));
    }

    TEST_F(PhysicsQuery3DTest, EquallyNearCollidersComeInTheOrderTheirBodiesWereMade) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format("{}{}", Marker("First", 0.0f, 2.0f), Marker("Second", 0.0f, 2.0f))));
        EXPECT_EQ(Require(Physics3D().RayCast(kAbove, kBelow)).node, &Node("First"));
        EXPECT_EQ(RayNames(kAbove, kBelow), (Vector<String>{"First", "Second"}));
    }

    TEST_F(PhysicsQuery3DTest, ABodyOfSeveralCollidersNamesTheOneThatWasMet) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(kRig));

        const PhysicsQueryHit hit = Require(Physics3D().RayCast({2.0f, 10.0f, 0.0f}, {2.0f, 0.0f, 0.0f}));
        EXPECT_EQ(hit.collider, &Component<SphereColliderComponent>("Right"));
        EXPECT_EQ(hit.node, &Node("Right"));
        EXPECT_EQ(hit.bodyNode, &Node("Rig"));
        EXPECT_EQ(RayNames(kRigLeftEnd, kRigRightEnd), (Vector<String>{"Left", "Right"}));
    }

    TEST_F(PhysicsQuery3DTest, AMeshIsOneHitHoweverManyTrianglesTheRayCrossesAndOnlyFromItsFront) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format(R"(<node name="Ground"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="MeshColliderComponent" model="{}"/></components></node>
            <node name="Gem"><components><component type="TransformComponent" x="15"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="ConvexHullColliderComponent" model="{}"/></components></node>)",
                                                   ModelFile("bumps.glb"), ModelFile("gem.glb"))));
        // Through the pad of the model, 0.8 m above its ground
        Vector<PhysicsQueryHit> hits;
        Physics3D().RayCastAll({-5.0f, 10.0f, -5.0f}, {-5.0f, -10.0f, -5.0f}, {}, hits);
        ASSERT_EQ(NamesOf(hits), (Vector<String>{"Ground"}));
        EXPECT_NEAR(hits[0].distance, 9.2f, kExact);
        EXPECT_NEAR(hits[0].normal.y, 1.0f, kExact);

        EXPECT_TRUE(RayNames({-5.0f, -10.0f, -5.0f}, {-5.0f, 10.0f, -5.0f}).empty()) << "a triangle was met from behind";

        const PhysicsQueryHit gem = Require(Physics3D().RayCast({15.1f, 10.0f, 0.0f}, {15.1f, -10.0f, 0.0f}));
        EXPECT_EQ(gem.node, &Node("Gem"));
        EXPECT_NEAR(gem.point.y, 0.4f, 0.01f);
    }

    TEST_F(PhysicsQuery3DTest, ARotatedColliderIsMetWhereItIsAndARayThatStartsInsideHitsAtOnce) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format(R"(<node name="Beam"><components><component type="TransformComponent">{}</component><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="BoxColliderComponent"><size x="4" y="1" z="1"/></component></components></node>)",
                                                   kQuarterAboutZ)));
        EXPECT_NEAR(Require(Physics3D().RayCast(kAbove, kBelow)).distance, 8.0f, kExact);
        EXPECT_FALSE(Physics3D().RayCast({1.0f, 10.0f, 0.0f}, {1.0f, -10.0f, 0.0f})) << "the box was met where it would be unturned";

        const PhysicsQueryHit inside = Require(Physics3D().RayCast({}, {10.0f, 0.0f, 0.0f}));
        EXPECT_EQ(inside.distance, 0.0f);
        EXPECT_NEAR(inside.point.x, 0.0f, kExact);
        EXPECT_NEAR(inside.normal.x, -1.0f, kExact);
    }

    TEST_F(PhysicsQuery3DTest, DistancesAndPointsAreInSceneUnits) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" unitsPerMeter="100"/></components></node>
            <node name="Floor"><components><component type="TransformComponent" y="-50"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="BoxColliderComponent"><size x="2000" y="100" z="2000"/></component></components></node>)"));
        Step();

        const PhysicsQueryHit hit = Require(Physics3D().RayCast({100.0f, 500.0f, 0.0f}, {100.0f, -500.0f, 0.0f}));
        EXPECT_NEAR(hit.distance, 500.0f, 0.1f);
        EXPECT_NEAR(hit.point.x, 100.0f, 0.1f);
        EXPECT_NEAR(hit.point.y, 0.0f, 0.1f);

        const PhysicsQueryHit ball = Require(Physics3D().ShapeCast(PhysicsQueryShape::Sphere(50.0f), {100.0f, 500.0f, 0.0f}, {100.0f, -500.0f, 0.0f}));
        EXPECT_NEAR(ball.distance, 450.0f, 0.1f);
        EXPECT_NEAR(ball.point.y, 0.0f, 0.1f);
        EXPECT_EQ(OverlapNames(PhysicsQueryShape::Box({10.0f, 10.0f, 10.0f}), {100.0f, 4.0f, 0.0f}), (Vector<String>{"Floor"}));
        EXPECT_TRUE(OverlapNames(PhysicsQueryShape::Box({10.0f, 10.0f, 10.0f}), {100.0f, 6.0f, 0.0f}).empty());
    }

    TEST_F(PhysicsQuery3DTest, AFilterNamesTheLayersToMeetWhateverTheCollidersMeet) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format("{}{}{}", Marker("Wall", 0.0f, 6.0f, R"(collisionLayer="Wall")", R"(<collisionMask><item value="Nobody"/></collisionMask>)"),
                                                   Marker("Plain", 0.0f, 4.0f), Marker("Glass", 0.0f, 2.0f, R"(collisionLayer="Glass")"))));
        const Array<PoolString, 1> walls{"Wall"_intern};
        const Array<PoolString, 1> plain{"Default"_intern};
        const Array<PoolString, 2> both{"Glass"_intern, "Wall"_intern};
        const Array<PoolString, 1> unknown{"Water"_intern};

        EXPECT_EQ(RayNames(kAbove, kBelow), (Vector<String>{"Wall", "Plain", "Glass"}));
        EXPECT_EQ(RayNames(kAbove, kBelow, OnLayers(walls)), (Vector<String>{"Wall"}));
        EXPECT_EQ(RayNames(kAbove, kBelow, OnLayers(plain)), (Vector<String>{"Plain"}));
        EXPECT_EQ(RayNames(kAbove, kBelow, OnLayers(both)), (Vector<String>{"Wall", "Glass"}));
        EXPECT_TRUE(RayNames(kAbove, kBelow, OnLayers(unknown)).empty());
        EXPECT_EQ(Require(Physics3D().RayCast(kAbove, kBelow, OnLayers(plain))).node, &Node("Plain")) << "a nearer collider of another layer was not passed";
    }

    TEST_F(PhysicsQuery3DTest, TheBodyOfTheCasterAndSensorsAreLeftOut) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format("{}{}{}", kRig, Marker("Trigger", -2.0f, 6.0f, R"(sensor="true")"), Marker("Under", -2.0f, 1.0f))));
        const Vec3 from{-2.0f, 10.0f, 0.0f};
        const Vec3 to{-2.0f, 0.0f, 0.0f};

        EXPECT_EQ(RayNames(from, to), (Vector<String>{"Left", "Under"}));
        const PhysicsQueryFilter filter = Ignoring(Node("Rig"));
        EXPECT_EQ(RayNames(from, to, filter), (Vector<String>{"Under"}));
        EXPECT_EQ(Require(Physics3D().RayCast(from, to, filter)).node, &Node("Under"));
    }

    TEST_F(PhysicsQuery3DTest, WhatWasRemovedOrSwitchedOffSinceTheStepIsNotMet) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format("{}{}{}{}", kRig, Marker("Off", 4.0f, 3.0f), Marker("Gone", 6.0f, 3.0f), Marker("Last", 8.0f, 3.0f))));
        ASSERT_EQ(RayNames(kRigLeftEnd, kRigRightEnd), (Vector<String>{"Left", "Right", "Off", "Gone", "Last"}));

        // The bodies of "Rig" still hold both shapes until the next step
        Node("Left").RemoveComponent("SphereColliderComponent"_intern);
        EXPECT_EQ(RayNames(kRigLeftEnd, kRigRightEnd), (Vector<String>{"Right", "Off", "Gone", "Last"}));
        Component<SphereColliderComponent>("Right").SetEnabled(false);
        EXPECT_EQ(RayNames(kRigLeftEnd, kRigRightEnd), (Vector<String>{"Off", "Gone", "Last"}));
        Component<RigidBodyComponent>("Off").SetEnabled(false);
        EXPECT_EQ(RayNames(kRigLeftEnd, kRigRightEnd), (Vector<String>{"Gone", "Last"}));
        Main().GetRootNode().RemoveChild(&Node("Gone"));
        EXPECT_EQ(RayNames(kRigLeftEnd, kRigRightEnd), (Vector<String>{"Last"}));
        EXPECT_EQ(Require(Physics3D().RayCast(kRigLeftEnd, kRigRightEnd)).node, &Node("Last"));

        Step();
        EXPECT_EQ(RayNames(kRigLeftEnd, kRigRightEnd), (Vector<String>{"Last"}));
    }

    TEST_F(PhysicsQuery3DTest, ARayOfNoLengthOrWithEndsThatAreNoPlaceMeetsNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(ContactFloor3D()));
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        const Vec3 inFloor{0.0f, -0.5f, 0.0f};

        EXPECT_FALSE(Physics3D().RayCast(inFloor, inFloor));
        EXPECT_FALSE(Physics3D().RayCast({kNan, 10.0f, 0.0f}, kBelow));
        EXPECT_FALSE(Physics3D().RayCast(kAbove, {0.0f, -kInfinity, 0.0f}));
        EXPECT_FALSE(Physics3D().RayCast(kAbove, {0.0f, -std::numeric_limits<float>::max(), 0.0f}));
        EXPECT_TRUE(RayNames({0.0f, kInfinity, 0.0f}, kBelow).empty());
    }

    TEST_F(PhysicsQuery3DTest, AMovedShapeStopsWhereItsSurfaceMeetsTheFirstCollider) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format("{}{}", ContactFloor3D(), Marker("Ball", 5.0f, 2.0f))));
        const auto fall = [this](const PhysicsQueryShape& shape) { return Require(Physics3D().ShapeCast(shape, kAbove, kBelow)); };

        const PhysicsQueryHit sphere = fall(PhysicsQueryShape::Sphere(0.5f));
        EXPECT_EQ(sphere.node, &Node("Floor"));
        EXPECT_NEAR(sphere.distance, 9.5f, kExact);
        EXPECT_NEAR(sphere.point.y, 0.0f, kExact);
        EXPECT_NEAR(sphere.normal.y, 1.0f, kExact);
        EXPECT_NEAR(fall(PhysicsQueryShape::Box({1.0f, 2.0f, 1.0f})).distance, 9.0f, kExact);
        EXPECT_NEAR(fall(PhysicsQueryShape::Capsule(0.5f, 3.0f)).distance, 8.5f, kExact);
        // Beside the ball: the line of the centre misses it and the sphere does not
        const Vec3 above{5.8f, 10.0f, 0.0f};
        const Vec3 below{5.8f, -10.0f, 0.0f};
        EXPECT_EQ(Require(Physics3D().RayCast(above, below)).node, &Node("Floor"));
        EXPECT_EQ(Require(Physics3D().ShapeCast(PhysicsQueryShape::Sphere(0.5f), above, below)).node, &Node("Ball"));
    }

    TEST_F(PhysicsQuery3DTest, ARotationTurnsTheQueriedShape) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(ContactFloor3D()));
        constexpr Quat kQuarter{0.0f, 0.0f, 0.70710678f, 0.70710678f};  // about Z
        const auto fall = [this](const PhysicsQueryShape& shape) { return Require(Physics3D().ShapeCast(shape, kAbove, kBelow)).distance; };

        EXPECT_NEAR(fall(PhysicsQueryShape::Box({4.0f, 1.0f, 1.0f}, kQuarter)), 8.0f, kExact);
        EXPECT_NEAR(fall(PhysicsQueryShape::Capsule(0.5f, 3.0f, kQuarter)), 9.5f, kExact);
        const Vec3 overFloor{0.0f, 1.0f, 0.0f};
        EXPECT_TRUE(OverlapNames(PhysicsQueryShape::Box({4.0f, 1.0f, 1.0f}), overFloor).empty());
        EXPECT_EQ(OverlapNames(PhysicsQueryShape::Box({4.0f, 1.0f, 1.0f}, kQuarter), overFloor), (Vector<String>{"Floor"}));
    }

    TEST_F(PhysicsQuery3DTest, ACastThatStartsInOverlapHitsAtOnceWhicheverWayItGoes) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(ContactFloor3D()));
        for (const PhysicsQueryShape& shape : {PhysicsQueryShape::Sphere(0.5f), PhysicsQueryShape::Box({1.0f, 1.0f, 1.0f}), PhysicsQueryShape::Capsule(0.5f, 2.0f)}) {
            for (const float end : {10.0f, -10.0f}) {
                const PhysicsQueryHit hit = Require(Physics3D().ShapeCast(shape, {0.0f, 0.3f, 0.0f}, {0.0f, end, 0.0f}));
                EXPECT_EQ(hit.distance, 0.0f);
                EXPECT_NEAR(hit.normal.y, 1.0f, kExact) << "the normal does not lead out of the floor";
            }
        }
    }

    TEST_F(PhysicsQuery3DTest, AnOverlapGivesEveryColliderTheShapeTouchesOnceInTheOrderOfTheBodies) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format(R"({}{}<node name="Ground"><components><component type="TransformComponent" y="-5"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="MeshColliderComponent" model="{}"/></components></node>)",
                                                   Marker("First", 0.0f, 0.0f), Marker("Second", 1.2f, 1.2f), ModelFile("bumps.glb"))));
        // Touching "Second" at its corner only, where a sphere of the same reach does not
        EXPECT_EQ(OverlapNames(PhysicsQueryShape::Sphere(1.0f), {}), (Vector<String>{"First"}));
        EXPECT_EQ(OverlapNames(PhysicsQueryShape::Box({2.0f, 2.0f, 2.0f}), {}), (Vector<String>{"First", "Second"}));
        EXPECT_EQ(OverlapNames(PhysicsQueryShape::Capsule(0.8f, 4.0f), {}), (Vector<String>{"First", "Second"}));
        // Many triangles of the mesh
        EXPECT_EQ(OverlapNames(PhysicsQueryShape::Box({18.0f, 2.0f, 18.0f}), {0.0f, -4.5f, 0.0f}), (Vector<String>{"Ground"}));
        EXPECT_TRUE(OverlapNames(PhysicsQueryShape::Sphere(1.0f), {0.0f, 20.0f, 0.0f}).empty());

        Vector<PhysicsQueryHit> hits;
        Physics3D().Overlap(PhysicsQueryShape::Sphere(0.5f), {0.0f, 0.8f, 0.0f}, {}, hits);
        ASSERT_EQ(NamesOf(hits), (Vector<String>{"First"}));
        EXPECT_EQ(hits[0].distance, 0.0f);
        EXPECT_NEAR(hits[0].point.y, 0.5f, kExact);
        EXPECT_NEAR(hits[0].normal.y, 1.0f, kExact);
    }

    TEST_F(PhysicsQuery3DTest, AShapeQueryLeavesOutOtherLayersTheCastersBodySensorsAndWhatWasRemoved) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format("{}{}{}", kRig, Marker("Trigger", -2.0f, 6.0f, R"(sensor="true")"), Marker("Under", -2.0f, 1.0f, R"(collisionLayer="Wall")"))));
        const Array<PoolString, 1> walls{"Wall"_intern};
        const PhysicsQueryShape ball = PhysicsQueryShape::Sphere(0.25f);
        const PhysicsQueryShape all = PhysicsQueryShape::Box({20.0f, 20.0f, 20.0f});
        const Vec3 from{-2.0f, 10.0f, 0.0f};
        const Vec3 to{-2.0f, 0.0f, 0.0f};
        const auto met = [&](const PhysicsQueryFilter& filter) { return Require(Physics3D().ShapeCast(ball, from, to, filter)).node; };

        EXPECT_EQ(met({}), &Node("Left"));
        EXPECT_EQ(met(OnLayers(walls)), &Node("Under"));
        EXPECT_EQ(met(Ignoring(Node("Rig"))), &Node("Under"));
        EXPECT_EQ(OverlapNames(all, {}), (Vector<String>{"Left", "Right", "Under"}));
        EXPECT_EQ(OverlapNames(all, {}, OnLayers(walls)), (Vector<String>{"Under"}));
        EXPECT_EQ(OverlapNames(all, {}, Ignoring(Node("Rig"))), (Vector<String>{"Under"}));

        Node("Left").RemoveComponent("SphereColliderComponent"_intern);
        EXPECT_EQ(met({}), &Node("Under"));
        EXPECT_EQ(OverlapNames(all, {}), (Vector<String>{"Right", "Under"}));
    }

    TEST_F(PhysicsQuery3DTest, SizesThatMakeNoShapeMeetNothingAndTheSmallestAreRaised) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(ContactFloor3D()));
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        const Vec3 touching{};
        const PhysicsQueryShape none[] = {PhysicsQueryShape::Sphere(0.0f),
                                          PhysicsQueryShape::Sphere(-1.0f),
                                          PhysicsQueryShape::Sphere(kNan),
                                          PhysicsQueryShape::Sphere(kInfinity),
                                          PhysicsQueryShape::Box({1.0f, 0.0f, 1.0f}),
                                          PhysicsQueryShape::Box({1.0f, 1.0f, -1.0f}),
                                          PhysicsQueryShape::Box({kNan, 1.0f, 1.0f}),
                                          PhysicsQueryShape::Capsule(0.0f, 2.0f),
                                          PhysicsQueryShape::Capsule(0.5f, -2.0f),
                                          PhysicsQueryShape::Capsule(0.5f, kNan)};
        for (const PhysicsQueryShape& shape : none) {
            EXPECT_TRUE(OverlapNames(shape, touching).empty()) << "size " << shape.size.x << " radius " << shape.radius << " height " << shape.height;
            EXPECT_FALSE(Physics3D().ShapeCast(shape, kAbove, kBelow));
        }
        // A box thinner than the rounding Jolt gives its edges, a radius below the least it holds, a capsule with no segment and a turn that is none
        const PhysicsQueryShape held[] = {PhysicsQueryShape::Box({1.0f, 1.0e-4f, 1.0f}), PhysicsQueryShape::Sphere(1.0e-9f), PhysicsQueryShape::Capsule(0.5f, 0.0f),
                                          PhysicsQueryShape::Box({1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 0.0f})};
        for (const PhysicsQueryShape& shape : held) {
            EXPECT_EQ(OverlapNames(shape, touching), (Vector<String>{"Floor"}));
            EXPECT_TRUE(Physics3D().ShapeCast(shape, kAbove, kBelow));
        }

        const PhysicsQueryShape ball = PhysicsQueryShape::Sphere(0.5f);
        EXPECT_FALSE(Physics3D().ShapeCast(ball, touching, touching)) << "a cast of no length is no overlap";
        EXPECT_FALSE(Physics3D().ShapeCast(ball, {kNan, 10.0f, 0.0f}, kBelow));
        EXPECT_FALSE(Physics3D().ShapeCast(ball, kAbove, {0.0f, -kInfinity, 0.0f}));
        EXPECT_TRUE(OverlapNames(ball, {0.0f, kInfinity, 0.0f}).empty());
        EXPECT_NEAR(Require(Physics3D().ShapeCast(ball, kAbove, {0.0f, -1.0e6f, 0.0f})).distance, 9.5f, 0.5f);
    }

    TEST_F(PhysicsQuery3DTest, AWarmShapeQueryAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format(R"({}{}<node name="Ground"><components><component type="TransformComponent" y="1"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="MeshColliderComponent" model="{}"/></components></node>)",
                                                   ContactFloor3D(), kRig, ModelFile("bumps.glb"))));
        const PhysicsQueryShape shapes[] = {PhysicsQueryShape::Sphere(4.0f), PhysicsQueryShape::Box({8.0f, 8.0f, 8.0f}), PhysicsQueryShape::Capsule(4.0f, 9.0f)};
        Vector<PhysicsQueryHit> hits;
        const auto query = [&] {
            for (const PhysicsQueryShape& shape : shapes) {
                Physics3D().Overlap(shape, {0.0f, 2.0f, 0.0f}, {}, hits);
                static_cast<void>(Physics3D().ShapeCast(shape, kAbove, kBelow));
                static_cast<void>(Physics3D().ShapeCast(shape, {0.0f, 1.0f, 0.0f}, kBelow));  // from inside
            }
        };
        query();
        ASSERT_GE(hits.size(), 4u);

        ExpectNoAllocations(query);
    }

    TEST_F(PhysicsQuery3DTest, AWarmRayCastAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(LoadStepped(Format("{}{}{}{}", ContactFloor3D(), kRig, Marker("Ball", 0.0f, 3.0f, R"(collisionLayer="Wall")"),
                                                   Format(R"(<node name="Ground"><components><component type="TransformComponent" y="1"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="MeshColliderComponent" model="{}"/></components></node>)",
                                                          ModelFile("bumps.glb")))));
        const Array<PoolString, 2> layers{"Wall"_intern, "Default"_intern};
        Vector<PhysicsQueryHit> hits;
        const auto query = [&] {
            Physics3D().RayCastAll(kRigLeftEnd, kRigRightEnd, OnLayers(layers), hits);
            static_cast<void>(Physics3D().RayCast(kAbove, kBelow, OnLayers(layers)));
        };
        query();
        ASSERT_EQ(hits.size(), 3u);

        ExpectNoAllocations(query);
    }

}  // namespace BECore::Tests
