// The debug draw of a 3D physics scene: what it adds to a frame, where the camera of the scene shows it, in which colours

#include <BECore/Physics/PhysicsDebugDrawTestSupport.h>
#include <BECore/Physics/PhysicsRopeTestSupport.h>
#include <BECore/Renderer/RendererManager.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/DistanceJointComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <cmath>

namespace BECore::Tests {

    namespace {

        /// 10 m in front of the origin. With a vertical field of 90 degrees an output 600 high shows 300 / depth pixels per metre
        constexpr StringView kCamera = R"(<node name="Camera"><components><component type="TransformComponent" z="10"/>
            <component type="Camera3DComponent" fovYDegrees="90" nearPlane="1" farPlane="100"/></components></node>)";
        constexpr float kEyeDepth = 10.0f;
        constexpr float kFocalPixels = 300.0f;
        /// How far a vertex of a line may be from the edge it draws, in output pixels
        constexpr float kLineReach = 1.0f;

        constexpr StringView kBoxOfTwo = R"(<component type="BoxColliderComponent"><size x="2" y="2" z="2"/></component>)";
        constexpr StringView kSphere = R"(<component type="SphereColliderComponent" radius="1"/>)";

        /// A body at (@p x, @p y, 0) with the elements @p colliders, and @p inside as the content of its transform
        String BodyNode(StringView name, float x, float y, StringView bodyType, StringView colliders, StringView inside = {}) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}">{}</component><component type="RigidBodyComponent" bodyType="{}"/>{}</components></node>)",
                          name, x, y, inside, bodyType, colliders);
        }

        Vec2 Project(const Vec3& point) {
            const float scale = kFocalPixels / (kEyeDepth - point.z);
            return {400.0f + point.x * scale, 300.0f - point.y * scale};
        }

        float DistanceToSegment(const Vec2& point, const Vec2& from, const Vec2& to) {
            const Vec2 along = to - from;
            const Vec2 offset = point - from;
            const float length = along.x * along.x + along.y * along.y;
            const float t = length > 0.0f ? eastl::clamp((offset.x * along.x + offset.y * along.y) / length, 0.0f, 1.0f) : 0.0f;
            const Vec2 gap = offset - along * t;
            return std::hypot(gap.x, gap.y);
        }

        /// A world with no gravity, so a joined body stays where it was authored, with the attributes @p attributes
        String StillWorld(StringView attributes = {}) {
            return Format(R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" {}><gravity x="0" y="0" z="0"/></component></components></node>)", attributes);
        }

        /// A joint of the kind @p kind between the bodies of two nodes, with the elements @p children
        String JointNode(StringView name, StringView kind, StringView bodyA, StringView bodyB, StringView attributes = {}, StringView children = {}) {
            return Format(R"(<node name="{}"><components><component type="{}JointComponent" bodyA="{}" bodyB="{}" {}>{}</component></components></node>)", name, kind, bodyA, bodyB, attributes,
                          children);
        }

        /// The vertices are the 12 edges of the box about @p center with the half sides given, as the camera shows it: all of them and nothing else
        void ExpectWireBox(const Vector<GeometryVertex>& vertices, const Vec3& center, const Vec3& halfX, const Vec3& halfY, const Vec3& halfZ) {
            Array<Vec2, 8> corners;
            for (uint32_t i = 0; i < corners.size(); ++i) {
                corners[i] = Project(center + ((i & 1u) != 0 ? halfX : -halfX) + ((i & 2u) != 0 ? halfY : -halfY) + ((i & 4u) != 0 ? halfZ : -halfZ));
            }
            ASSERT_FALSE(vertices.empty());
            for (const GeometryVertex& vertex : vertices) {
                float nearest = 1e9f;
                for (uint32_t i = 0; i < corners.size(); ++i) {
                    for (const uint32_t axis : {1u, 2u, 4u}) {
                        nearest = eastl::min(nearest, DistanceToSegment({vertex.x, vertex.y}, corners[i], corners[i ^ axis]));
                    }
                }
                EXPECT_LE(nearest, kLineReach) << vertex.x << ", " << vertex.y;
            }
            for (const Vec2& corner : corners) {
                EXPECT_TRUE(eastl::any_of(vertices.begin(), vertices.end(), [&corner](const GeometryVertex& vertex) { return std::hypot(vertex.x - corner.x, vertex.y - corner.y) <= kLineReach; }))
                    << corner.x << ", " << corner.y;
            }
        }

        /// The vertices within @p reach pixels of where the camera shows @p center, on both axes
        Vector<GeometryVertex> Around(const Vector<GeometryVertex>& vertices, const Vec3& center, float reach) {
            const Vec2 middle = Project(center);
            Vector<GeometryVertex> near;
            for (const GeometryVertex& vertex : vertices) {
                if (std::abs(vertex.x - middle.x) <= reach && std::abs(vertex.y - middle.y) <= reach) {
                    near.push_back(vertex);
                }
            }
            return near;
        }

        struct DrawnLine {
            Vec2 from;
            Vec2 to;
        };

        /// The line each quad of @p color draws; a point is a line across itself
        Vector<DrawnLine> LinesOf(const Vector<GeometryVertex>& vertices, b2HexColor color) {
            Vector<DrawnLine> lines;
            for (size_t i = 0; i + 3 < vertices.size(); i += 4) {
                const auto middle = [&](size_t a, size_t b) { return Vec2{vertices[i + a].x + vertices[i + b].x, vertices[i + a].y + vertices[i + b].y} * 0.5f; };
                if (IsColor(vertices[i].color, color)) {
                    lines.push_back({middle(0, 3), middle(1, 2)});
                }
            }
            return lines;
        }

        /// Whether a line or a point of @p color passes where the camera shows @p place
        bool IsDrawnAt(const Vector<GeometryVertex>& vertices, const Vec3& place, b2HexColor color) {
            const Vector<DrawnLine> lines = LinesOf(vertices, color);
            return eastl::any_of(lines.begin(), lines.end(), [&place](const auto& line) { return DistanceToSegment(Project(place), line.from, line.to) <= kLineReach; });
        }

        /// Whether a line of @p color runs from where the camera shows @p from to where it shows @p to
        bool IsLineDrawn(const Vector<GeometryVertex>& vertices, const Vec3& from, const Vec3& to, b2HexColor color) {
            const auto isAt = [](const Vec2& end, const Vec3& place) { return std::hypot(end.x - Project(place).x, end.y - Project(place).y) <= kLineReach; };
            const Vector<DrawnLine> lines = LinesOf(vertices, color);
            return eastl::any_of(lines.begin(), lines.end(), [&](const auto& line) { return isAt(line.from, from) && isAt(line.to, to); });
        }

        /// The one contact drawn, alone: a point where the camera shows @p place and a normal straight up from it, as from a floor listed before what rests on it
        void ExpectContactAt(const Vector<GeometryVertex>& vertices, const Vec3& place, float reach) {
            constexpr float kNormalMetres = 0.3f;
            ASSERT_EQ(CountColor(vertices, b2_colorBlue), 4u);
            ASSERT_EQ(CountColor(vertices, b2_colorDimGray), 4u);
            ASSERT_EQ(vertices.size(), 8u);
            Vec2 middle;
            for (const GeometryVertex& vertex : vertices) {
                if (IsColor(vertex.color, b2_colorBlue)) {
                    middle = middle + Vec2{vertex.x, vertex.y} * 0.25f;
                }
            }
            EXPECT_NEAR(middle.x, Project(place).x, reach);
            EXPECT_NEAR(middle.y, Project(place).y, reach);
            const Vec2 tip{middle.x, middle.y - kNormalMetres * (Project(place + Vec3{1.0f, 0.0f, 0.0f}).x - Project(place).x)};
            float top = middle.y;
            for (const GeometryVertex& vertex : vertices) {
                if (IsColor(vertex.color, b2_colorDimGray)) {
                    EXPECT_LE(DistanceToSegment({vertex.x, vertex.y}, middle, tip), kLineReach) << vertex.x << ", " << vertex.y;
                    top = eastl::min(top, vertex.y);
                }
            }
            EXPECT_NEAR(top, tip.y, kLineReach);
        }

        class PhysicsDebugDraw3DTest : public PhysicsModelScene3DTest {
        protected:
            void SetUp() override {
                PhysicsModelScene3DTest::SetUp();
                _renderer = New<RecordingRenderer>();
                CoreManager::GetRendererManager().SetRenderer(_renderer);
            }

            void TearDown() override {
                PhysicsModelScene3DTest::TearDown();
                CoreManager::GetRendererManager().SetRenderer({});
            }

            /// A 3D scene with a camera and @p nodes
            void LoadSeen(StringView nodes) {
                Load(Format("{}{}{}", kWorld3D, kCamera, nodes));
            }

            /// A scene of joints and bodies with no gravity, built by one step
            void LoadJoined(StringView nodes, StringView worldAttributes = {}) {
                Load(Format("{}{}{}", StillWorld(worldAttributes), kCamera, nodes));
                Step();
            }

            Vector<GeometryVertex> Draw() {
                return DrawDebugFrame(*_renderer, Main());
            }

            IntrusivePtr<RecordingRenderer> _renderer;
        };

    }  // namespace

    TEST_F(PhysicsDebugDraw3DTest, NothingIsAddedWhileOffNorWithoutACamera) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", kWorld3D, BodyNode("Box", 0.0f, 0.0f, "Static", kBoxOfTwo))));
        {
            const ScopedDebugDraw debug;
            EXPECT_TRUE(Draw().empty());
            Step();
            EXPECT_TRUE(Draw().empty());
        }
        ASSERT_NO_FATAL_FAILURE(LoadSeen(BodyNode("Box", 0.0f, 0.0f, "Static", kBoxOfTwo)));
        ASSERT_FALSE(PhysicsDebugDraw::GetInstance().GetOptions().enabled);
        EXPECT_TRUE(Draw().empty());
    }

    TEST_F(PhysicsDebugDraw3DTest, ABoxIsOutlinedWhereTheCameraShowsItBeforeAndAfterAStep) {
        const ScopedDebugDraw debug;
        ASSERT_NO_FATAL_FAILURE(LoadSeen(BodyNode("Box", 0.0f, 0.0f, "Static", kBoxOfTwo)));
        _renderer->TakeRenderCounters();

        const Vector<GeometryVertex> preview = Draw();
        ASSERT_FALSE(Physics3D().IsBuilt());
        ASSERT_NO_FATAL_FAILURE(ExpectWireBox(preview, {}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}));
        EXPECT_EQ(CountColor(preview, b2_colorPaleGreen), preview.size());

        Step();
        const Vector<GeometryVertex> built = Draw();
        EXPECT_EQ(built.size(), preview.size());
        EXPECT_TRUE(IsCovered(built, preview));
        EXPECT_EQ(_renderer->PeekRenderCounters().primitives, 0u);
    }

    TEST_F(PhysicsDebugDraw3DTest, AnOffsetAndATurnOfTheBodyMoveTheOutline) {
        const ScopedDebugDraw debug;
        constexpr StringView kOffset = R"(<component type="BoxColliderComponent"><size x="2" y="2" z="2"/><offset x="3" y="1"/></component>)";
        ASSERT_NO_FATAL_FAILURE(LoadSeen(BodyNode("Box", 0.0f, 0.0f, "Static", kOffset)));
        ASSERT_NO_FATAL_FAILURE(ExpectWireBox(Draw(), {3.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}));
        Step();
        ASSERT_NO_FATAL_FAILURE(ExpectWireBox(Draw(), {3.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}));

        // An eighth of a turn about Z
        ASSERT_NO_FATAL_FAILURE(LoadSeen(BodyNode("Box", -2.0f, 0.0f, "Static", kBoxOfTwo, R"(<rotation x="0" y="0" z="0.3826834" w="0.9238795"/>)")));
        const float half = std::sqrt(0.5f);
        ASSERT_NO_FATAL_FAILURE(ExpectWireBox(Draw(), {-2.0f, 0.0f, 0.0f}, {half, half, 0.0f}, {-half, half, 0.0f}, {0.0f, 0.0f, 1.0f}));
        Step();
        ASSERT_NO_FATAL_FAILURE(ExpectWireBox(Draw(), {-2.0f, 0.0f, 0.0f}, {half, half, 0.0f}, {-half, half, 0.0f}, {0.0f, 0.0f, 1.0f}));
    }

    TEST_F(PhysicsDebugDraw3DTest, EveryKindOfShapeIsOutlinedAsTheWorldPlacesIt) {
        const ScopedDebugDraw debug;
        const String nodes = Format("{}{}{}{}{}{}", BodyNode("Sphere", -6.0f, 3.0f, "Static", kSphere),
                                    BodyNode("Capsule", -2.0f, 3.0f, "Static", R"(<component type="CapsuleColliderComponent" radius="0.5" height="3" axis="X"/>)"),
                                    BodyNode("Hull", 2.0f, 3.0f, "Static", Format(R"(<component type="ConvexHullColliderComponent" model="{}"/>)", ModelFile("gem.glb"))),
                                    BodyNode("Mesh", 6.0f, 3.0f, "Static", Format(R"(<component type="MeshColliderComponent" model="{}"/>)", ModelFile("big.glb"))),
                                    BodyNode("Sensor", -2.0f, -3.0f, "Static", R"(<component type="SphereColliderComponent" radius="1" sensor="true"/>)"),
                                    BodyNode("Two", 3.0f, -3.0f, "Static",
                                             R"(<component type="SphereColliderComponent" radius="0.5"><offset x="-1"/></component>
                                                <component type="BoxColliderComponent"><size x="1" y="1" z="1"/><offset x="1"/></component>)",
                                             R"(<rotation x="0" y="0.3826834" z="0" w="0.9238795"/>)"));
        ASSERT_NO_FATAL_FAILURE(LoadSeen(nodes));

        const Vector<GeometryVertex> preview = Draw();
        ASSERT_FALSE(Physics3D().IsBuilt());
        for (const Vec3& place : {Vec3{-6.0f, 3.0f, 0.0f}, Vec3{-2.0f, 3.0f, 0.0f}, Vec3{2.0f, 3.0f, 0.0f}, Vec3{6.0f, 3.0f, 0.0f}, Vec3{-2.0f, -3.0f, 0.0f}, Vec3{3.0f, -3.0f, 0.0f}}) {
            EXPECT_FALSE(Around(preview, place, 50.0f).empty()) << place.x << ", " << place.y;
        }
        EXPECT_GT(CountColor(preview, b2_colorWheat), 0u);
        Step();
        // The preview spoiled no record: the step still makes every body
        for (const PhysicsBodyRecord3D& record : Physics3D().GetState().bodies.GetAll()) {
            EXPECT_FALSE(record.body.IsInvalid()) << record.component->GetNode().GetName().CStr();
        }
        const Vector<GeometryVertex> built = Draw();

        EXPECT_EQ(preview.size(), built.size());
        EXPECT_TRUE(IsCovered(preview, built));
        EXPECT_TRUE(IsCovered(built, preview));
    }

    TEST_F(PhysicsDebugDraw3DTest, ColoursTellTheTypesAndSleepApart) {
        const ScopedDebugDraw debug;
        debug->contacts = false;
        const String floor = BodyNode("Floor", 0.0f, -0.5f, "Static", R"(<component type="BoxColliderComponent"><size x="20" y="1" z="2"/></component>)");
        constexpr StringView kBall = R"(<component type="SphereColliderComponent" radius="0.5"/>)";
        const String awake =
            Format(R"(<node name="Awake"><components><component type="TransformComponent" x="-3" y="0.5"/><component type="RigidBodyComponent" sleepAllowed="false"/>{}</components></node>)", kBall);
        const String nodes = Format("{}{}{}{}{}{}", floor, awake, BodyNode("Asleep", 3.0f, 0.5f, "Dynamic", kBall), BodyNode("Kinematic", -6.0f, 4.0f, "Kinematic", kBall),
                                    BodyNode("Sensor", 0.0f, 4.0f, "Static", R"(<component type="SphereColliderComponent" radius="0.5" sensor="true"/>)"),
                                    BodyNode("Weightless", 6.0f, 4.0f, "Dynamic", R"(<component type="SphereColliderComponent" radius="0.5" density="0"/>)"));
        ASSERT_NO_FATAL_FAILURE(LoadSeen(nodes));
        Step(kSettleSteps);
        ASSERT_FALSE(Component<RigidBodyComponent>("Asleep").IsAwake());

        const Vector<GeometryVertex> vertices = Draw();

        // The lines of the floor, at the foot of a ball, are left out of what is asked of the ball
        const auto isAll = [&vertices](const Vec3& place, b2HexColor color) {
            const Vector<GeometryVertex> near = Around(vertices, place, 20.0f);
            const size_t floorLines = CountColor(near, b2_colorPaleGreen);
            return CountColor(near, color) > 0 && CountColor(near, color) + floorLines == near.size();
        };
        EXPECT_TRUE(isAll({-3.0f, 0.5f, 0.0f}, b2_colorPink));
        EXPECT_TRUE(isAll({3.0f, 0.5f, 0.0f}, b2_colorGray));
        EXPECT_TRUE(isAll({-6.0f, 4.0f, 0.0f}, b2_colorRoyalBlue));
        EXPECT_TRUE(isAll({0.0f, 4.0f, 0.0f}, b2_colorWheat));
        EXPECT_TRUE(isAll({6.0f, 4.0f, 0.0f}, b2_colorRed));
        EXPECT_GT(CountColor(vertices, b2_colorPaleGreen), 0u);
    }

    TEST_F(PhysicsDebugDraw3DTest, WhatWasSwitchedOffOrLeftSinceTheLastStepIsNotDrawn) {
        const ScopedDebugDraw debug;
        debug->bounds = true;
        ASSERT_NO_FATAL_FAILURE(
            LoadSeen(Format("{}{}{}", BodyNode("Off", -3.0f, 0.0f, "Static", kBoxOfTwo), BodyNode("Hidden", 0.0f, 0.0f, "Static", kBoxOfTwo), BodyNode("Stripped", 3.0f, 0.0f, "Static", kBoxOfTwo))));
        Step();
        ASSERT_FALSE(Draw().empty());
        debug->bounds = false;

        Component<RigidBodyComponent>("Off").SetEnabled(false);
        Component<BoxColliderComponent>("Hidden").SetEnabled(false);
        // The record of the collider still remembers the body that is gone
        Node("Stripped").RemoveComponent("RigidBodyComponent"_intern);

        EXPECT_TRUE(Draw().empty());
    }

    TEST_F(PhysicsDebugDraw3DTest, AResizedColliderIsOutlinedResizedWithoutAWorld) {
        const ScopedDebugDraw debug;
        ASSERT_NO_FATAL_FAILURE(LoadSeen(BodyNode("Box", 0.0f, 0.0f, "Static", kBoxOfTwo)));
        ASSERT_FALSE(Draw().empty());

        Component<BoxColliderComponent>("Box").SetSize({4.0f, 2.0f, 2.0f});

        ASSERT_NO_FATAL_FAILURE(ExpectWireBox(Draw(), {}, {2.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}));
    }

    TEST_F(PhysicsDebugDraw3DTest, BoundsAreALayerOfTheirOwnThatNeedsAWorld) {
        const ScopedDebugDraw debug;
        ASSERT_NO_FATAL_FAILURE(LoadSeen(BodyNode("Ball", 0.0f, 0.0f, "Static", kSphere)));
        const size_t shapesOnly = Draw().size();
        debug->bounds = true;
        EXPECT_EQ(Draw().size(), shapesOnly);
        Step();

        const Vector<GeometryVertex> bounded = Draw();
        EXPECT_GT(CountColor(bounded, b2_colorGold), 0u);
        EXPECT_EQ(bounded.size() - CountColor(bounded, b2_colorGold), shapesOnly);

        debug->shapes = false;
        ASSERT_NO_FATAL_FAILURE(ExpectWireBox(Draw(), {}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}));
    }

    TEST_F(PhysicsDebugDraw3DTest, WithoutAWorldAModelIsCookedOnceWhileItsColliderMovesAndReleasedByTheBuild) {
        const ScopedDebugDraw debug;
        const String nodes = Format(R"(<node name="Body"><components><component type="TransformComponent"/><component type="RigidBodyComponent" bodyType="Static"/></components>
            <children><node name="Part"><components><component type="TransformComponent"/><component type="ConvexHullColliderComponent" model="{}"/></components></node></children></node>)",
                                    ModelFile("big.glb"));
        ASSERT_NO_FATAL_FAILURE(LoadSeen(nodes));
        const PhysicsWorld3DState& state = Physics3D().GetState();
        const Vector<GeometryVertex> before = Draw();
        ASSERT_FALSE(before.empty());

        Require(Node("Part").FindTransform()).SetPosition({3.0f, 0.0f, 0.0f});
        const Vector<GeometryVertex> moved = Draw();

        ASSERT_FALSE(moved.empty());
        EXPECT_FALSE(IsCovered(moved, before));
        EXPECT_EQ(state.previewShapes.GetCookCount(), 1u);

        Step();
        EXPECT_EQ(state.previewShapes.GetEntryCount(), 0u);
        for (const PhysicsColliderRecord3D& record : state.colliders.GetAll()) {
            EXPECT_EQ(record.preview.shape, nullptr);
            EXPECT_EQ(record.preview.model, nullptr);
        }
    }

    TEST_F(PhysicsDebugDraw3DTest, WithoutAWorldWhatItWouldRefuseIsLeftOutSilently) {
        const ScopedDebugDraw debug;
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}{}", BodyNode("Tiny", 0.0f, 0.0f, "Static", R"(<component type="SphereColliderComponent" radius="0.0001"/>)"),
                                                BodyNode("Flat", 2.0f, 0.0f, "Static", R"(<component type="Polygon2DColliderComponent"/>)"),
                                                BodyNode("Moving", -3.0f, 0.0f, "Dynamic", Format(R"(<component type="MeshColliderComponent" model="{}"/>)", ModelFile("big.glb"))))));
        LogRecorder log;

        EXPECT_TRUE(Draw().empty());

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Physics"}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
    }

    TEST_F(PhysicsDebugDraw3DTest, AContactShowsItsPointAndNormalAlsoAsleepAndGoesWithTheBody) {
        const ScopedDebugDraw debug;
        debug->shapes = false;
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", ContactFloor3D(), ContactBall3D("Ball", 1.0f, 0.5f))));
        EXPECT_TRUE(Draw().empty());
        Step(2);
        ASSERT_NO_FATAL_FAILURE(ExpectContactAt(Draw(), {1.0f, 0.0f, 0.0f}, 1.5f));

        Step(kSettleSteps);
        ASSERT_FALSE(Component<RigidBodyComponent>("Ball").IsAwake());
        ASSERT_NO_FATAL_FAILURE(ExpectContactAt(Draw(), {1.0f, 0.0f, 0.0f}, 1.5f));
        debug->contacts = false;
        EXPECT_TRUE(Draw().empty());
        debug->contacts = true;

        Main().GetRootNode().RemoveChild(&Node("Ball"));
        Step();
        EXPECT_TRUE(Draw().empty());
    }

    TEST_F(PhysicsDebugDraw3DTest, AContactFollowsABodyThatSlidesWhileItsLayerIsOn) {
        const ScopedDebugDraw debug;
        debug->shapes = false;
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", ContactFloor3D(), ContactBall3D("Ball", -3.0f, 0.5f))));
        Step(2);
        Component<RigidBodyComponent>("Ball").SetLinearVelocity({4.0f, 0.0f, 0.0f});

        Step(kStepsPerSecond / 2);

        const float x = Require(Node("Ball").FindTransform()).GetPosition().x;
        ASSERT_GT(x, -2.0f);
        // The contacts of a step are found before the bodies move, so the point is a step behind the ball
        ASSERT_NO_FATAL_FAILURE(ExpectContactAt(Draw(), {x, 0.0f, 0.0f}, 4.0f));
    }

    TEST_F(PhysicsDebugDraw3DTest, TheContactsLayerChangesNothingOfTheContactArrays) {
        const ScopedDebugDraw debug;
        // A threshold that pairs already touching reach, so that what the layer adds runs beside every kind of record
        String nodes = Format("{}{}", R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent" hitSpeedThreshold="0.05"/></components></node>)", ContactFloor3D());
        for (int i = 0; i < 12; ++i) {
            nodes += ContactBall3D(Format("Ball{}", i), 0.35f * static_cast<float>(i % 3), 0.6f + 1.05f * static_cast<float>(i));
        }
        const auto run = [&](bool contacts, uint32_t threads) {
            debug->contacts = contacts;
            Load(nodes);
            Physics3D().SetThreadCount(threads);
            String log;
            for (int i = 0; i < 3 * kStepsPerSecond; ++i) {
                Step();
                log += DumpContacts();
            }
            return log;
        };
        const String off = run(false, 1);
        EXPECT_NE(off.find("BeginTouch"), String::npos);
        EXPECT_NE(off.find("EndTouch"), String::npos);
        EXPECT_NE(off.find("Hit"), String::npos);

        EXPECT_EQ(run(true, 1), off);
#if !BE_SINGLE_THREAD
        EXPECT_EQ(run(true, 8), off);
        EXPECT_GT(Physics3D().GetThreadCount(), 1u);
#endif
    }

    TEST_F(PhysicsDebugDraw3DTest, AJointShowsWithItsLayerAloneAndGoesAtOnceWhenDisabledOrRemoved) {
        const ScopedDebugDraw debug;
        debug->shapes = false;
        debug->contacts = false;
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}{}", BodyNode("Pivot", -3.0f, 0.0f, "Static", {}), BodyNode("Bob", 3.0f, 0.0f, "Static", {}), JointNode("Joint", "Distance", "Pivot", "Bob"))));
        EXPECT_TRUE(Draw().empty());
        Step();

        const Vector<GeometryVertex> joined = Draw();
        EXPECT_TRUE(IsDrawnAt(joined, {}, b2_colorWhite));
        debug->joints = false;
        EXPECT_TRUE(Draw().empty());
        debug->joints = true;

        Component<DistanceJointComponent>("Joint").SetEnabled(false);
        EXPECT_TRUE(Draw().empty());
        Component<DistanceJointComponent>("Joint").SetEnabled(true);
        ASSERT_FALSE(Draw().empty());

        Main().GetRootNode().RemoveChild(&Node("Joint"));
        EXPECT_TRUE(Draw().empty());
    }

    TEST_F(PhysicsDebugDraw3DTest, EveryKindOfJointShowsItsAnchorsInItsColours) {
        const ScopedDebugDraw debug;
        debug->shapes = false;
        debug->contacts = false;
        const String hinge = Format("{}{}{}", BodyNode("HingeA", -6.0f, 3.0f, "Static", {}), BodyNode("HingeB", -5.0f, 3.0f, "Dynamic", {}),
                                    JointNode("Hinge", "Revolute", "HingeA", "HingeB", {}, R"(<axis x="0" y="1" z="0"/><anchorB x="-1"/>)"));
        const String slider = Format("{}{}{}", BodyNode("SliderA", 3.0f, 3.0f, "Static", {}), BodyNode("SliderB", 5.0f, 3.0f, "Dynamic", {}),
                                     JointNode("Slider", "Prismatic", "SliderA", "SliderB", {}, R"(<axis x="1" y="0" z="0"/>)"));
        const String distance = Format("{}{}{}", BodyNode("RodA", -6.0f, -3.0f, "Static", {}), BodyNode("RodB", -2.0f, -3.0f, "Dynamic", {}), JointNode("Rod", "Distance", "RodA", "RodB"));
        const String weld = Format("{}{}{}", BodyNode("WeldA", 3.0f, -3.0f, "Static", {}), BodyNode("WeldB", 7.0f, -3.0f, "Dynamic", {}),
                                   JointNode("Weld", "Weld", "WeldA", "WeldB", {}, R"(<anchorA x="2"/><anchorB x="-2"/>)"));
        ASSERT_NO_FATAL_FAILURE(LoadJoined(Format("{}{}{}{}", hinge, slider, distance, weld)));

        const Vector<GeometryVertex> vertices = Draw();

        EXPECT_TRUE(IsDrawnAt(vertices, {-6.0f, 3.0f, 0.0f}, b2_colorGold));
        EXPECT_TRUE(IsDrawnAt(vertices, {-6.0f, 3.2f, 0.0f}, b2_colorGray)) << "the axis of the hinge";
        EXPECT_TRUE(IsDrawnAt(vertices, {-6.0f, 2.8f, 0.0f}, b2_colorGray));
        EXPECT_TRUE(IsDrawnAt(vertices, {-5.8f, 3.0f, 0.0f}, b2_colorBlue)) << "the arm of body B";

        EXPECT_TRUE(IsDrawnAt(vertices, {3.0f, 3.0f, 0.0f}, b2_colorGray));
        EXPECT_TRUE(IsDrawnAt(vertices, {5.0f, 3.0f, 0.0f}, b2_colorBlue));
        EXPECT_TRUE(IsDrawnAt(vertices, {4.5f, 3.0f, 0.0f}, b2_colorDimGray));
        EXPECT_TRUE(IsLineDrawn(vertices, {2.0f, 3.0f, 0.0f}, {4.0f, 3.0f, 0.0f}, b2_colorGray)) << "the axis of the slider";

        EXPECT_TRUE(IsLineDrawn(vertices, {-6.0f, -3.0f, 0.0f}, {-2.0f, -3.0f, 0.0f}, b2_colorWhite));

        EXPECT_TRUE(IsLineDrawn(vertices, {3.0f, -3.0f, 0.0f}, {5.0f, -3.0f, 0.0f}, b2_colorDarkOrange));
        EXPECT_TRUE(IsLineDrawn(vertices, {5.0f, -3.0f, 0.0f}, {7.0f, -3.0f, 0.0f}, b2_colorDarkCyan));
        EXPECT_TRUE(IsDrawnAt(vertices, {5.25f, -3.0f, 0.125f}, b2_colorDarkOrange)) << "the box of body A";
    }

    TEST_F(PhysicsDebugDraw3DTest, AnAnchorOfATurnedBodyWithAnOffsetColliderIsDrawnWhereItWasAuthored) {
        const ScopedDebugDraw debug;
        debug->shapes = false;
        // A quarter turn about Z, so the centre of mass is 2 above the node and the anchor 1 above it
        const String bob = BodyNode("Bob", 2.0f, 0.0f, "Dynamic", R"(<component type="BoxColliderComponent"><size x="1" y="1" z="1"/><offset x="2"/></component>)",
                                    R"(<rotation x="0" y="0" z="0.70710678" w="0.70710678"/>)");
        ASSERT_NO_FATAL_FAILURE(LoadJoined(Format("{}{}{}", BodyNode("Pivot", -4.0f, 1.0f, "Static", {}), bob, JointNode("Rod", "Distance", "Pivot", "Bob", {}, R"(<anchorB x="1"/>)"))));

        EXPECT_TRUE(IsLineDrawn(Draw(), {-4.0f, 1.0f, 0.0f}, {2.0f, 1.0f, 0.0f}, b2_colorWhite));
    }

    TEST_F(PhysicsDebugDraw3DTest, TheArmsOfAHingeLimitStandAtItsAnglesFromTheZeroOfTheJoint) {
        const ScopedDebugDraw debug;
        debug->shapes = false;
        // Body B is authored a quarter turn ahead of body A, which is the zero all the same
        const String nodes = Format("{}{}{}", BodyNode("Pivot", 0.0f, 0.0f, "Static", {}), BodyNode("Arm", 0.0f, 0.0f, "Dynamic", {}, R"(<rotation x="0" y="0" z="0.70710678" w="0.70710678"/>)"),
                                    JointNode("Hinge", "Revolute", "Pivot", "Arm", R"(enableLimit="true" lowerAngle="-45" upperAngle="90")"));
        ASSERT_NO_FATAL_FAILURE(LoadJoined(nodes, R"(unitsPerMeter="10")"));
        // A quarter of a metre
        constexpr float kArm = 2.5f;
        const float diagonal = kArm * std::sqrt(0.5f);

        const Vector<GeometryVertex> zero = Draw();

        EXPECT_TRUE(IsLineDrawn(zero, {}, {diagonal, -diagonal, 0.0f}, b2_colorGreen));
        EXPECT_TRUE(IsLineDrawn(zero, {}, {0.0f, kArm, 0.0f}, b2_colorRed));
        EXPECT_TRUE(IsLineDrawn(zero, {}, {kArm, 0.0f, 0.0f}, b2_colorBlue));

        // An eighth of a turn further: the arm of body B follows it, the limit stays with body A
        Require(Node("Arm").FindTransform()).SetRotation({0.0f, 0.0f, 0.9238795f, 0.3826834f});
        Step();
        const Vector<GeometryVertex> turned = Draw();

        EXPECT_TRUE(IsLineDrawn(turned, {}, {diagonal, diagonal, 0.0f}, b2_colorBlue));
        EXPECT_TRUE(IsLineDrawn(turned, {}, {0.0f, kArm, 0.0f}, b2_colorRed));
    }

    TEST_F(PhysicsDebugDraw3DTest, TheEndsOfASliderLimitStandAlongItsAxisFromTheAnchorOfBodyA) {
        const ScopedDebugDraw debug;
        debug->shapes = false;
        const String nodes = Format("{}{}{}", BodyNode("Rail", 0.0f, 0.0f, "Static", {}), BodyNode("Cart", 3.0f, 0.0f, "Dynamic", {}),
                                    JointNode("Slider", "Prismatic", "Rail", "Cart", R"(enableLimit="true" lowerTranslation="-8" upperTranslation="5")", R"(<axis x="1" y="0" z="0"/>)"));
        ASSERT_NO_FATAL_FAILURE(LoadJoined(nodes, R"(unitsPerMeter="10")"));

        const Vector<GeometryVertex> vertices = Draw();

        EXPECT_TRUE(IsDrawnAt(vertices, {-8.0f, 0.0f, 0.0f}, b2_colorGreen));
        EXPECT_FALSE(IsDrawnAt(vertices, {5.0f, 0.0f, 0.0f}, b2_colorGreen));
        EXPECT_TRUE(IsDrawnAt(vertices, {5.0f, 0.0f, 0.0f}, b2_colorRed));
        EXPECT_FALSE(IsDrawnAt(vertices, {-8.0f, 0.0f, 0.0f}, b2_colorRed));
        EXPECT_TRUE(IsLineDrawn(vertices, {-8.0f, 0.0f, 0.0f}, {5.0f, 0.0f, 0.0f}, b2_colorGray));
    }

    TEST_F(PhysicsDebugDraw3DTest, ADistanceLimitShowsOnlyTheBoundsThatWereWritten) {
        const ScopedDebugDraw debug;
        debug->shapes = false;
        const auto spring = [](StringView name, StringView bodyA, StringView bodyB, StringView bounds) {
            return JointNode(name, "Distance", bodyA, bodyB, Format(R"(enableSpring="true" springHertz="2" enableLimit="true" {})", bounds));
        };
        const String nodes =
            Format("{}{}{}{}{}{}", BodyNode("Both", -5.0f, 3.0f, "Static", {}), BodyNode("BothBob", 0.0f, 3.0f, "Dynamic", {}), spring("Two", "Both", "BothBob", R"(minLength="2" maxLength="8")"),
                   BodyNode("Upper", -5.0f, -3.0f, "Static", {}), BodyNode("UpperBob", 0.0f, -3.0f, "Dynamic", {}), spring("One", "Upper", "UpperBob", R"(maxLength="8")"));
        ASSERT_NO_FATAL_FAILURE(LoadJoined(nodes));

        const Vector<GeometryVertex> vertices = Draw();

        EXPECT_TRUE(IsDrawnAt(vertices, {-3.0f, 3.0f, 0.0f}, b2_colorLightGreen));
        EXPECT_TRUE(IsDrawnAt(vertices, {3.0f, 3.0f, 0.0f}, b2_colorRed));
        EXPECT_TRUE(IsLineDrawn(vertices, {-3.0f, 3.0f, 0.0f}, {3.0f, 3.0f, 0.0f}, b2_colorGray));
        EXPECT_TRUE(IsDrawnAt(vertices, {3.0f, -3.0f, 0.0f}, b2_colorRed));
        EXPECT_FALSE(IsDrawnAt(vertices, {-5.0f, -3.0f, 0.0f}, b2_colorLightGreen));
        EXPECT_FALSE(IsDrawnAt(vertices, {1.0f, -3.0f, 0.0f}, b2_colorGray));
    }

    TEST_F(PhysicsDebugDraw3DTest, ARopeIsDrawnAsItWouldBeLaidWithoutAWorldAndAsItHangsWithOne) {
        const ScopedDebugDraw debug;
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}{}", Peg("Left", -2.0f, 1.0f), Peg("Right", 2.0f, 1.0f), Rope("Left", "Right", R"(segments="4" radius="0.1" length="6")"))));
        // Twice three metres over a chord of four: bent in the middle down to here
        const Vec3 middle{0.0f, 1.0f - std::sqrt(5.0f), 0.0f};

        const Vector<GeometryVertex> laid = Draw();

        ASSERT_FALSE(Physics3D().IsBuilt());
        EXPECT_TRUE(Component<RopeComponent>("Rope").GetParticles().empty());
        EXPECT_TRUE(IsLineDrawn(laid, {-2.0f, 1.0f, 0.0f}, (Vec3{-2.0f, 1.0f, 0.0f} + middle) * 0.5f, b2_colorViolet));
        EXPECT_TRUE(IsLineDrawn(laid, (Vec3{2.0f, 1.0f, 0.0f} + middle) * 0.5f, {2.0f, 1.0f, 0.0f}, b2_colorViolet));
        // The ring of the middle particle reaches its radius above and below, where no segment passes
        EXPECT_TRUE(IsDrawnAt(laid, middle + Vec3{0.0f, 0.1f, 0.0f}, b2_colorViolet));
        EXPECT_TRUE(IsDrawnAt(laid, middle - Vec3{0.0f, 0.1f, 0.0f}, b2_colorViolet));
        EXPECT_EQ(CountColor(laid, b2_colorYellow), 8u);
        EXPECT_TRUE(IsDrawnAt(laid, {-2.0f, 1.0f, 0.0f}, b2_colorYellow));
        EXPECT_TRUE(IsDrawnAt(laid, {2.0f, 1.0f, 0.0f}, b2_colorYellow));

        Step(kStepsPerSecond / 2);
        const Vector<GeometryVertex> hanging = Draw();

        const Span<const Vec3> particles = Component<RopeComponent>("Rope").GetParticles();
        ASSERT_EQ(particles.size(), 5u);
        for (size_t i = 0; i + 1 < particles.size(); ++i) {
            EXPECT_TRUE(IsLineDrawn(hanging, particles[i], particles[i + 1], b2_colorViolet)) << i;
        }
        EXPECT_EQ(CountColor(hanging, b2_colorYellow), 8u);

        debug->shapes = false;
        EXPECT_TRUE(Draw().empty());
        debug->shapes = true;
        Component<RopeComponent>("Rope").SetEnabled(false);
        EXPECT_TRUE(Draw().empty());
    }

    TEST_F(PhysicsDebugDraw3DTest, WithoutAWorldARopeIsLaidFromTheJointsOfItsModelAndOneAStepWouldRefuseIsLeftOutSilently) {
        const ScopedDebugDraw debug;
        GlbBuilder builder;
        const Vector<uint8_t> file = builder.Build(R"("nodes":[{"name":"j0"},{"name":"j1","translation":[2,0,0]}])");
        WriteModel("pair.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));
        constexpr StringView kSkinned = R"(<node name="Skinned"><components><component type="TransformComponent" y="1"/>
            <component type="ModelRendererComponent" model="physics_models/pair.glb"/>
            <component type="RopeComponent" radius="0"><joints><item value="j0"/><item value="j1"/></joints></component></components></node>)";
        ASSERT_NO_FATAL_FAILURE(LoadSeen(Format("{}{}", kSkinned, Rope("Nowhere", "", R"(length="1")"))));
        const LogRecorder log;

        const Vector<GeometryVertex> vertices = Draw();

        EXPECT_EQ(vertices.size(), 4u) << "the one segment of the skinned rope, whose ends are free";
        EXPECT_TRUE(IsLineDrawn(vertices, {0.0f, 1.0f, 0.0f}, {2.0f, 1.0f, 0.0f}, b2_colorViolet));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Physics"}), 0u);
    }

    TEST_F(PhysicsDebugDraw3DTest, ASteadyFrameAllocatesNothing) {
        const ScopedDebugDraw debug;
        debug->bounds = true;
        // The ball rests on the floor from the first step, so the frames of the built world draw a contact too
        const String shapes = Format("{}{}{}{}{}", ContactFloor3D(), ContactBall3D("Ball", -6.0f, 0.5f), BodyNode("Sphere", -3.0f, 0.0f, "Static", kSphere),
                                     BodyNode("Hull", 0.0f, 0.0f, "Static", Format(R"(<component type="ConvexHullColliderComponent" model="{}"/>)", ModelFile("gem.glb"))),
                                     BodyNode("Mesh", 3.0f, 0.0f, "Static", Format(R"(<component type="MeshColliderComponent" model="{}"/>)", ModelFile("big.glb"))));
        const String bodies = Format("{}{}", BodyNode("Pivot", -2.0f, 5.0f, "Static", {}), BodyNode("Bob", 2.0f, 5.0f, "Dynamic", {}));
        const String joints =
            Format("{}{}{}{}", JointNode("Hinge", "Revolute", "Pivot", "Bob", R"(enableLimit="true" lowerAngle="-45" upperAngle="45")", R"(<anchorB x="-4"/>)"),
                   JointNode("Slider", "Prismatic", "Pivot", "Bob", R"(enableLimit="true" lowerTranslation="-1" upperTranslation="5")", R"(<axis x="1" y="0" z="0"/>)"),
                   JointNode("Spring", "Distance", "Pivot", "Bob", R"(enableSpring="true" springHertz="2" enableLimit="true" minLength="1" maxLength="6")"), JointNode("Weld", "Weld", "Pivot", "Bob"));
        const String ropes = Format("{}{}{}", Peg("Hook", -2.0f, 3.0f), Peg("Other", 2.0f, 3.0f), Rope("Hook", "Other", R"(length="6")"));
        const String nodes = Format("{}{}{}{}", shapes, bodies, joints, ropes);
        ASSERT_NO_FATAL_FAILURE(LoadSeen(nodes));
        const auto frame = [this] {
            _renderer->ClearCalls();
            Main().Draw();
        };
        const auto warm = [&frame] {
            frame();
            frame();
        };
        warm();
        const AllocCount preview = CountAllocations(frame);
        Step();
        warm();
        const AllocCount built = CountAllocations(frame);
        ASSERT_FALSE(_renderer->calls.empty());
        for (const b2HexColor color : {b2_colorGreen, b2_colorDimGray, b2_colorLightGreen, b2_colorDarkOrange, b2_colorViolet}) {
            EXPECT_GT(CountColor(_renderer->calls.front().vertices, color), 0u);
        }

        if (!AllocTracker::kEnabled) {
            GTEST_SKIP() << kNoAllocTracker;
        }
        EXPECT_EQ(preview.count, 0u);
        EXPECT_EQ(built.count, 0u);
    }

}  // namespace BECore::Tests
