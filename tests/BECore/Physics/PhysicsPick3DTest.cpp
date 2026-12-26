// The pick of a 3D scene where nodes have colliders: the shape stands for what the node draws, a node that draws nothing is met by its shape, the shapes follow
// their nodes with and without a built world, and a warm pick allocates nothing

#include <BECore/Control/ControlService.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/Clickable3DComponent.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/PointerTarget3DComponent.h>
#include <BECore/Scene/Spatial/SceneClickControl.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/UIInputEvents.h>
#include <Physics/Components/MeshColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>

namespace BECore::Tests {

    namespace {

        constexpr float kExact = 1.0e-3f;
        constexpr Vec2 kOutput{800.0f, 600.0f};
        constexpr float kEyeHeight = 10.0f;

        // Looks straight down from kEyeHeight with a vertical angle of 90 degrees: +X is right on the picture and +Z is down
        constexpr StringView kEye = R"(<node name="Eye"><components>
            <component type="TransformComponent" y="10"><rotation x="-0.70710678" y="0" z="0" w="0.70710678"/></component>
            <component type="Camera3DComponent" fovYDegrees="90" nearPlane="1" farPlane="50"/>
        </components></node>)";

        constexpr StringView kStaticBody = R"(<component type="RigidBodyComponent" bodyType="Static"/>)";
        constexpr StringView kUnitBall = R"(<component type="SphereColliderComponent" radius="1"/>)";
        constexpr StringView kSensorBall = R"(<component type="SphereColliderComponent" radius="0.5" sensor="true"/>)";
        constexpr StringView kSlab = R"(<component type="BoxColliderComponent"><size x="4" y="1" z="4"/></component>)";
        constexpr StringView kTarget = R"(<component type="Clickable3DComponent" actionName="Open"/>)";

        /// Where the camera of kEye shows the point @p world
        Vec2 PixelOf(const Vec3& world) {
            const float pixelsPerUnit = kOutput.y * 0.5f / (kEyeHeight - world.y);
            return {kOutput.x * 0.5f + world.x * pixelsPerUnit, kOutput.y * 0.5f + world.z * pixelsPerUnit};
        }

        const Vec2 kMiddle{kOutput.x * 0.5f, kOutput.y * 0.5f};
        // Over the top of the cube of CubeNode() near its corner, where the ball of kUnitBall in it is not
        const Vec2 kCorner = PixelOf({0.9f, 1.0f, 0.9f});

        String Node3D(StringView name, const Vec3& position, StringView components) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}"/>{}</components></node>)", name, position.x, position.y, position.z, components);
        }

        /// A static body with the colliders @p shapes, which draws nothing
        String BareNode(StringView name, const Vec3& position, StringView shapes, StringView more = {}) {
            return Node3D(name, position, Format("{}{}{}", kStaticBody, shapes, more));
        }

        /// A mesh of a cube of side @p side, with @p components after it
        String CubeNode(StringView name, StringView components, float side = 2.0f) {
            return Node3D(name, {}, Format(R"(<component type="MeshRendererComponent"><size x="{}" y="{}" z="{}"/></component>{})", side, side, side, components));
        }

        class PhysicsPick3DTest : public PhysicsModelScene3DTest {
        protected:
            void SetUp() override {
                PhysicsModelScene3DTest::SetUp();
                _renderer = New<RecordingRenderer>();
                _renderer->width = kOutput.x;
                _renderer->height = kOutput.y;
                CoreManager::GetRendererManager().SetRenderer(_renderer);
            }

            void TearDown() override {
                PhysicsModelScene3DTest::TearDown();
                CoreManager::GetRendererManager().SetRenderer({});
            }

            /// A drawn scene of the 3D world, the camera of kEye and @p nodes, with no step made
            void LoadDrawn(StringView nodes) {
                ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", kWorld3D, kEye, nodes)));
                Main().Draw();
            }

            SceneSpatialSystem& Spatial() const {
                // Every scene here has a camera, so it has the system
                return *Main().FindSystem<SceneSpatialSystem>();
            }

            /// The name of the node that the pick of @p kind finds at @p pixel, empty for none
            StringView PickedAt(const Vec2& pixel, SpatialPickKind kind = SpatialPickKind::Pointer) const {
                const Optional<SpatialHit> hit = Spatial().PickAt(pixel, kind);
                return hit ? hit->component->GetNode().GetName().ToStringView() : StringView{};
            }

            StringView EditorPickedAt(const Vec2& pixel) const {
                return PickedAt(pixel, SpatialPickKind::Editor);
            }

            void MoveTo(StringView node, const Vec3& position) const {
                Require(Node(node).FindTransform()).SetPosition(position);
            }

            IntrusivePtr<RecordingRenderer> _renderer;
        };

    }  // namespace

    TEST_F(PhysicsPick3DTest, AColliderStandsForTheMeshOfItsNode) {
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(CubeNode("Crate", Format("{}{}", kStaticBody, kUnitBall))));

        for (const bool built : {false, true}) {
            if (built) {
                Step();
            }
            ASSERT_EQ(Physics3D().IsBuilt(), built);
            const SpatialHit hit = Require(Spatial().PickAt(kMiddle));
            EXPECT_EQ(hit.component, &Component<MeshRendererComponent>("Crate"));
            EXPECT_NEAR(hit.depth, 9.0f, kExact) << "built " << built;
            EXPECT_EQ(PickedAt(kCorner), "") << "the corner of the box is outside the ball, built " << built;
            EXPECT_EQ(EditorPickedAt(kCorner), "");
        }
    }

    TEST_F(PhysicsPick3DTest, AColliderLargerThanTheMeshIsHitBeyondIt) {
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(CubeNode("Button", Format("{}{}", kStaticBody, kSlab), 1.0f)));

        const SpatialHit hit = Require(Spatial().PickAt(PixelOf({1.5f, 0.5f, 0.0f})));
        EXPECT_EQ(hit.component, &Component<MeshRendererComponent>("Button"));
        EXPECT_NEAR(hit.depth, 9.5f, kExact);
    }

    TEST_F(PhysicsPick3DTest, AShapeThatDrawsNothingCoversForThePlayerOnlyWithItsOwnTarget) {
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(Format("{}{}{}", CubeNode("Floor", ""), BareNode("Wall", {-4.0f, 0.0f, 0.0f}, kSlab), BareNode("Zone", {0.0f, 3.0f, 0.0f}, kSlab, kTarget))));

        EXPECT_EQ(PickedAt(PixelOf({-4.0f, 0.5f, 0.0f})), "") << "an invisible wall takes no press";
        EXPECT_EQ(EditorPickedAt(PixelOf({-4.0f, 0.5f, 0.0f})), "Wall");
        EXPECT_EQ(PickedAt(kMiddle), "Zone") << "the zone is in front of the floor";
        EXPECT_EQ(EditorPickedAt(kMiddle), "Zone");
        EXPECT_EQ(Spatial().FindTargetAt(kMiddle), &Component<Clickable3DComponent>("Zone"));

        Component<Clickable3DComponent>("Zone").SetEnabled(false);
        EXPECT_EQ(PickedAt(kMiddle), "Floor");
        EXPECT_EQ(EditorPickedAt(kMiddle), "Zone");
    }

    TEST_F(PhysicsPick3DTest, ASensorReplacesNoMeshAndTheEditorTakesABareOneLast) {
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(
            Format("{}{}{}", CubeNode("Crate", Format("{}{}", kStaticBody, kSensorBall)), BareNode("Trigger", {-4.0f, 3.0f, 0.0f}, kSensorBall), BareNode("Wall", {-4.0f, 0.0f, 0.0f}, kSlab))));
        const Vec2 overTrigger = PixelOf({-4.0f, 3.0f, 0.0f});

        EXPECT_EQ(PickedAt(kCorner), "Crate") << "by its box";
        EXPECT_EQ(EditorPickedAt(overTrigger), "Wall") << "behind the sensor, but solid";
        Node("Wall").RemoveComponent("BoxColliderComponent"_intern);
        EXPECT_EQ(EditorPickedAt(overTrigger), "Trigger");
        EXPECT_EQ(PickedAt(overTrigger), "");

        Insert(BareNode("Zone", {4.0f, 0.0f, 0.0f}, kSensorBall, kTarget));
        EXPECT_EQ(PickedAt(PixelOf({4.0f, 0.0f, 0.0f})), "Zone") << "a sensor with a target is a click zone";
    }

    TEST_F(PhysicsPick3DTest, ADisabledOrHiddenColliderTakesNoPart) {
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(Format("{}{}", CubeNode("Crate", Format("{}{}", kStaticBody, kUnitBall)), BareNode("Wall", {-4.0f, 0.0f, 0.0f}, kSlab))));
        const Vec2 overWall = PixelOf({-4.0f, 0.5f, 0.0f});

        for (const bool built : {false, true}) {
            if (built) {
                Step();
            }
            Component<SphereColliderComponent>("Crate").SetEnabled(false);
            EXPECT_EQ(PickedAt(kCorner), "Crate") << "by its box, built " << built;
            Component<SphereColliderComponent>("Crate").SetEnabled(true);

            EXPECT_EQ(EditorPickedAt(overWall), "Wall");
            Node("Wall").SetVisible(false);
            EXPECT_EQ(EditorPickedAt(overWall), "");
            Node("Wall").SetVisible(true);
            Node("Wall").SetEditorFlags(EditorFlags::Hidden);
            EXPECT_EQ(EditorPickedAt(overWall), "");
            Node("Wall").SetEditorFlags(EditorFlags::None);
        }
    }

    TEST_F(PhysicsPick3DTest, AColliderThatNoWorldWouldSimulateTakesNoPart) {
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(Format("{}{}", CubeNode("Crate", kUnitBall), Node3D("Loose", {-4.0f, 0.0f, 0.0f}, kSlab))));
        const Vec2 overLoose = PixelOf({-4.0f, 0.5f, 0.0f});

        EXPECT_EQ(PickedAt(kCorner), "Crate") << "without a body";
        EXPECT_EQ(EditorPickedAt(overLoose), "");

        Insert(BareNode("Still", {4.0f, 0.0f, 0.0f}, kSlab));
        EXPECT_EQ(EditorPickedAt(PixelOf({4.0f, 0.5f, 0.0f})), "Still");
        Component<RigidBodyComponent>("Still").SetEnabled(false);
        EXPECT_EQ(EditorPickedAt(PixelOf({4.0f, 0.5f, 0.0f})), "");
        Component<RigidBodyComponent>("Still").SetEnabled(true);
        Node("World3D").RemoveComponent("PhysicsWorld3DComponent"_intern);
        EXPECT_EQ(EditorPickedAt(PixelOf({4.0f, 0.5f, 0.0f})), "") << "a scene with no world";
    }

    TEST_F(PhysicsPick3DTest, ANodeMovedWhilePausedIsPickedWhereItIs) {
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(BareNode("Wall", {}, kSlab)));
        const Vec2 right = PixelOf({5.0f, 0.5f, 0.0f});

        for (const bool built : {false, true}) {
            if (built) {
                MoveTo("Wall", {});
                Step();
            }
            EXPECT_EQ(EditorPickedAt(kMiddle), "Wall");
            MoveTo("Wall", {5.0f, 0.0f, 0.0f});
            EXPECT_EQ(EditorPickedAt(kMiddle), "") << "built " << built;
            EXPECT_EQ(EditorPickedAt(right), "Wall") << "built " << built;
        }

        Node("Wall").RemoveComponent("BoxColliderComponent"_intern);
        EXPECT_EQ(EditorPickedAt(right), "") << "removed since the step";
    }

    TEST_F(PhysicsPick3DTest, AModelColliderIsMetByItsTrianglesAndABuiltWorldCooksNothing) {
        const String floor = Format(R"(<component type="MeshColliderComponent" model="{}"/>)", ModelFile("floor.glb"));
        const String gem = Format(R"(<component type="ConvexHullColliderComponent" model="{}"/>)", ModelFile("gem.glb"));
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(Format("{}{}", BareNode("Ground", {}, floor), BareNode("Gem", {0.0f, 3.0f, 0.0f}, gem))));
        const Vec2 beside = PixelOf({5.0f, 0.0f, 0.0f});

        EXPECT_EQ(EditorPickedAt(kMiddle), "Gem");
        EXPECT_EQ(EditorPickedAt(beside), "Ground");
        EXPECT_GT(Physics3D().GetState().previewShapes.GetCookCount(), 0u);

        Step();
        const uint32_t cooks = Physics3D().GetState().previewShapes.GetCookCount();
        EXPECT_EQ(EditorPickedAt(kMiddle), "Gem");
        EXPECT_EQ(EditorPickedAt(beside), "Ground");
        EXPECT_EQ(Physics3D().GetState().previewShapes.GetCookCount(), cooks) << "the shapes of the world";

        // Upside down, the floor faces away from the camera
        Require(Node("Ground").FindTransform()).SetRotation({1.0f, 0.0f, 0.0f, 0.0f});
        EXPECT_EQ(EditorPickedAt(beside), "");
    }

    TEST_F(PhysicsPick3DTest, ATerrainIsPickedAtItsColliderWithAndWithoutAWorld) {
        constexpr StringView kLand = R"(<component type="TerrainComponent"><size x="16" y="16"/></component><component type="TerrainColliderComponent"/>)";
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(BareNode("Land", {}, kLand)));
        const auto raise = [this](float height) { ASSERT_TRUE(Component<TerrainComponent>("Land").SetHeights(Vector<float>(9, height), 3).has_value()); };
        ASSERT_NO_FATAL_FAILURE(raise(0.0f));
        const Vec2 beside = PixelOf({5.0f, 0.0f, 0.0f});

        EXPECT_EQ(EditorPickedAt(beside), "Land");
        // Above the eye: the preview shape follows the terrain
        ASSERT_NO_FATAL_FAILURE(raise(20.0f));
        EXPECT_EQ(EditorPickedAt(beside), "");
        ASSERT_NO_FATAL_FAILURE(raise(0.0f));
        Step();
        EXPECT_EQ(EditorPickedAt(beside), "Land");
    }

    TEST_F(PhysicsPick3DTest, ScenePickNamesTheThreeDNodeWhereNothingTwoDIs) {
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(Format("{}{}", CubeNode("Crate", ""), BareNode("Wall", {-4.0f, 0.0f, 0.0f}, kSlab))));
        const Vec2 overWall = PixelOf({-4.0f, 0.5f, 0.0f});

        EXPECT_EQ(ScenePick::PickAt(Main(), kMiddle.x, kMiddle.y).node, &Node("Crate"));
        EXPECT_EQ(ScenePick::PickAt(Main(), overWall.x, overWall.y).node, &Node("Wall")) << "as the editor picks";
        EXPECT_EQ(ScenePick::PickAt(Main(), 5.0f, 5.0f).node, nullptr);

        Insert(Format(R"(<node name="Badge" layer="-5"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RectComponent" width="40" height="40"/>
            <component type="QuadRendererComponent"/></components></node>)",
                      kMiddle.x - 20.0f, kMiddle.y - 20.0f));
        Main().Draw();
        EXPECT_EQ(ScenePick::PickAt(Main(), kMiddle.x, kMiddle.y).node, &Node("Badge")) << "every 2D layer is over the 3D";
    }

    TEST_F(PhysicsPick3DTest, SceneClickPressesAtTheColliderAndSeesAClickZoneInFront) {
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(CubeNode("Crate", Format("{}{}{}", kStaticBody, kUnitBall, kTarget))));
        EngineEnvironment::UseSceneManager(_manager);
        ControlService service;
        RegisterSceneClickControl(service, [this] { return _manager->GetActiveScene(); });
        const ActionLog actions;

        const ControlReply clicked = CallControlText(service, 1, "scene_click", R"({"node":"Crate"})");
        ASSERT_TRUE(clicked.IsOk()) << clicked.Text().data();
        EXPECT_EQ(StringOf(clicked.Result(), "takenBy"), "node");
        EXPECT_EQ(actions.Total(), 1u);

        Insert(BareNode("Zone", {0.0f, 3.0f, 0.0f}, kSlab, kTarget));
        const ControlReply covered = CallControlText(service, 2, "scene_click", R"({"node":"Crate"})");
        EXPECT_EQ(covered.ErrorCode(), "not_clickable");
        EXPECT_NE(covered.ErrorMessage().find("covered: the click zone of node 'Zone'"), String::npos) << covered.ErrorMessage().c_str();
        EXPECT_EQ(actions.Total(), 1u);
        EngineEnvironment::UseSceneManager({});
    }

    TEST_F(PhysicsPick3DTest, AWarmPickAllocatesNothing) {
        const String floor = Format(R"(<component type="MeshColliderComponent" model="{}"/>)", ModelFile("floor.glb"));
        ASSERT_NO_FATAL_FAILURE(LoadDrawn(
            Format("{}{}{}", CubeNode("Crate", Format("{}{}", kStaticBody, kUnitBall)), BareNode("Zone", {-4.0f, 0.0f, 0.0f}, kSlab, kTarget), BareNode("Ground", {0.0f, -2.0f, 0.0f}, floor))));
        const auto pickAll = [this] {
            for (const SpatialPickKind kind : {SpatialPickKind::Pointer, SpatialPickKind::Editor}) {
                EXPECT_TRUE(Spatial().PickAt(kMiddle, kind));
                EXPECT_TRUE(Spatial().PickAt(PixelOf({-4.0f, 0.5f, 0.0f}), kind));
            }
        };

        for (const bool built : {false, true}) {
            if (built) {
                Step();
            }
            pickAll();
            ExpectNoAllocations(pickAll);
        }
    }

}  // namespace BECore::Tests
