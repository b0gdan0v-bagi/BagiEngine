#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Ray3.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/Camera3D.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/MeshRendererComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/MathTestSupport.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-4f;
        constexpr Vec2 kOutput{800.0f, 600.0f};
        constexpr float kEyeHeight = 10.0f;

        // Looks straight down from kEyeHeight with a vertical angle of 90 degrees: +X is right on the picture and +Z is down
        constexpr const char* kEye = R"(<node name="Eye"><components>
            <component type="TransformComponent" y="10"><rotation x="-0.70710678" y="0" z="0" w="0.70710678"/></component>
            <component type="Camera3DComponent" fovYDegrees="90" nearPlane="1" farPlane="50"/>
        </components></node>)";

        /// Where the camera of kEye shows the point @p world
        Vec2 PixelOf(const Vec3& world) {
            const float pixelsPerUnit = kOutput.y * 0.5f / (kEyeHeight - world.y);
            return {kOutput.x * 0.5f + world.x * pixelsPerUnit, kOutput.y * 0.5f + world.z * pixelsPerUnit};
        }

        const Vec2 kMiddle{kOutput.x * 0.5f, kOutput.y * 0.5f};

        String MeshNode(StringView name, const Vec3& position, const Vec3& size, StringView shape = "Box") {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}"/>)"
                          R"(<component type="MeshRendererComponent" shape="{}"><size x="{}" y="{}" z="{}"/></component></components></node>)",
                          name, position.x, position.y, position.z, shape, size.x, size.y, size.z);
        }

    }  // namespace

    class SpatialPickTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<RecordingRenderer>();
            _renderer->width = kOutput.x;
            _renderer->height = kOutput.y;
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        /// A scene of @p nodes with no camera but theirs, not drawn yet
        void LoadAsIs(StringView nodes) {
            const String xml = Format(R"(<SceneManager><scenes><scene type="Scene" name="Table"><nodes>{}</nodes></scene></scenes></SceneManager>)", nodes);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        /// A drawn scene of the camera of kEye and @p nodes
        void Load(StringView nodes) {
            ASSERT_NO_FATAL_FAILURE(LoadAsIs(Format("{}{}", kEye, nodes)));
            GetScene().Draw();
        }

        Scene& GetScene() const {
            return *_manager->GetSceneByName("Table"_intern);
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        TransformComponent& Transform(StringView name) const {
            return Require(Node(name).FindTransform());
        }

        Optional<SpatialHit> PickAt(const Vec2& pixel) const {
            // Every scene asked here has a spatial component, so it has the system
            return GetScene().FindSystem<SceneSpatialSystem>()->PickAt(pixel);
        }

        /// The name of the node whose mesh is picked at @p pixel, empty for none
        StringView PickedAt(const Vec2& pixel) const {
            const Optional<SpatialHit> hit = PickAt(pixel);
            return hit ? hit->component->GetNode().GetName().ToStringView() : StringView{};
        }

        float DepthAt(const Vec2& pixel) const {
            return Require(PickAt(pixel)).depth;
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SpatialPickTest, ABoxIsHitUpToItsProjectedEdges) {
        ASSERT_NO_FATAL_FAILURE(Load(MeshNode("Tile", {}, {2.0f, 2.0f, 2.0f})));

        EXPECT_EQ(PickedAt(kMiddle), "Tile");
        EXPECT_NEAR(DepthAt(kMiddle), 9.0f, kTolerance);
        // The top is 9 below the eye, so its half side of 1 is 33.3 pixels
        EXPECT_EQ(PickedAt({kMiddle.x + 33.0f, kMiddle.y}), "Tile");
        EXPECT_EQ(PickedAt({kMiddle.x + 34.0f, kMiddle.y}), "");
        EXPECT_EQ(PickedAt({kMiddle.x, kMiddle.y - 33.0f}), "Tile");
        EXPECT_EQ(PickedAt({kMiddle.x, kMiddle.y - 34.0f}), "");
    }

    TEST_F(SpatialPickTest, WhatARoundingTakesOffIsNotHit) {
        const String below = MeshNode("Floor", {0.0f, -2.0f, 0.0f}, {9.0f, 0.0f, 9.0f}, "Plane");
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", MeshNode("Tile", {}, {2.0f, 2.0f, 2.0f}, "RoundedBox"), below)));
        Require(Node("Tile").GetComponent<MeshRendererComponent>())._radius = 0.5f;

        EXPECT_EQ(PickedAt({kMiddle.x + 32.0f, kMiddle.y + 32.0f}), "Floor") << "the corner the rounding takes off";
        EXPECT_EQ(PickedAt({kMiddle.x + 26.0f, kMiddle.y + 26.0f}), "Tile") << "on the corner's arc";
        EXPECT_NEAR(DepthAt(kMiddle), 9.0f, kTolerance);
    }

    TEST_F(SpatialPickTest, ARoundedBoxOfHalfItsSizeIsABall) {
        ASSERT_NO_FATAL_FAILURE(Load(MeshNode("Ball", {}, {2.0f, 2.0f, 2.0f}, "RoundedBox")));
        Require(Node("Ball").GetComponent<MeshRendererComponent>())._radius = 100.0f;  // clamped to half the smallest side, as the mesh is

        // The silhouette of a ball of radius 1 at 10 from the eye: the sine of its half angle is 0.1
        const float rim = kOutput.y * 0.5f * 0.1f / std::sqrt(1.0f - 0.1f * 0.1f);
        EXPECT_EQ(PickedAt({kMiddle.x + rim - 0.2f, kMiddle.y}), "Ball");
        EXPECT_EQ(PickedAt({kMiddle.x + rim + 0.2f, kMiddle.y}), "");
        EXPECT_EQ(PickedAt({kMiddle.x + 22.0f, kMiddle.y + 22.0f}), "");
        EXPECT_NEAR(DepthAt(kMiddle), 9.0f, kTolerance);
    }

    TEST_F(SpatialPickTest, ARayEntersARoundedBoxAtItsShape) {
        constexpr Vec3 kHalf{3.0f, 2.0f, 1.0f};
        constexpr float kRadius = 0.5f;
        const float inArc = kRadius / std::sqrt(2.0f);
        const auto enter = [kHalf](const Vec3& origin, const Vec3& direction) { return Ray3{origin, direction}.EnterRoundedBox(kHalf, kRadius); };

        // The middles of three faces, each at the box's own depth
        EXPECT_NEAR(Require(enter({-10.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f})), 7.0f, kTolerance);
        EXPECT_NEAR(Require(enter({0.0f, 10.0f, 0.0f}, {0.0f, -2.0f, 0.0f})), 4.0f, kTolerance);
        EXPECT_NEAR(Require(enter({0.0f, 0.0f, 10.0f}, {0.0f, 0.0f, -1.0f})), 9.0f, kTolerance);

        // Into an edge along each axis, straight down the middle of its arc: toward the corner of the two other axes
        EXPECT_NEAR(Require(enter({0.0f, 1.5f + 10.0f, 0.5f + 10.0f}, {0.0f, -1.0f, -1.0f})), 10.0f - inArc, kTolerance);
        EXPECT_NEAR(Require(enter({2.5f + 10.0f, 0.0f, 0.5f + 10.0f}, {-1.0f, 0.0f, -1.0f})), 10.0f - inArc, kTolerance);
        EXPECT_NEAR(Require(enter({2.5f + 10.0f, 1.5f + 10.0f, 0.0f}, {-1.0f, -1.0f, 0.0f})), 10.0f - inArc, kTolerance);

        // Into the far corner, toward the middle of its ball
        const float inBall = kRadius / std::sqrt(3.0f);
        EXPECT_NEAR(Require(enter({-2.5f - 10.0f, -1.5f - 10.0f, -0.5f - 10.0f}, {1.0f, 1.0f, 1.0f})), 10.0f - inBall, kTolerance);

        // Grazing an edge: the line passes the arc's middle at a little less and a little more than the radius
        EXPECT_TRUE(enter({2.5f + 0.499f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}).has_value());
        EXPECT_FALSE(enter({2.5f + 0.501f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}).has_value());
        // Between the corner of the box and its ball
        EXPECT_FALSE(enter({2.9f, 10.0f, 0.9f}, {0.0f, -1.0f, 0.0f}).has_value());
        EXPECT_TRUE((Ray3{{2.9f, 10.0f, 0.9f}, {0.0f, -1.0f, 0.0f}}.EnterBox(kHalf)).has_value());

        // From inside the parameter is behind, and a shape that is all behind is not met
        EXPECT_NEAR(Require(enter({}, {1.0f, 0.0f, 0.0f})), -3.0f, kTolerance);
        EXPECT_FALSE(enter({10.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}).has_value());
    }

    TEST_F(SpatialPickTest, ARoundedBoxIsMetAsItIsTurnedAndScaled) {
        ASSERT_NO_FATAL_FAILURE(Load(MeshNode("Pill", {}, {2.0f, 2.0f, 2.0f}, "RoundedBox")));
        Require(Node("Pill").GetComponent<MeshRendererComponent>())._radius = 1.0f;
        Transform("Pill").SetScale({3.0f, 1.0f, 1.0f});
        Transform("Pill").SetRotation({0.0f, 0.70710678f, 0.0f, 0.70710678f});  // 90 degrees about Y: the long axis runs along Z

        EXPECT_EQ(PickedAt(PixelOf({0.0f, 0.0f, 2.8f})), "Pill");
        EXPECT_EQ(PickedAt(PixelOf({2.8f, 0.0f, 0.0f})), "");
        EXPECT_EQ(PickedAt(PixelOf({0.8f, 0.0f, 2.4f})), "") << "the box's corner, outside the ellipse the ball became";
        EXPECT_NEAR(DepthAt(kMiddle), 9.0f, kTolerance);
    }

    TEST_F(SpatialPickTest, ASphereIsHitAsTheEllipsoidThatFillsItsSize) {
        ASSERT_NO_FATAL_FAILURE(Load(MeshNode("Egg", {}, {4.0f, 2.0f, 2.0f}, "Sphere")));

        // Seen from above: an ellipse of half axes 2 and 1, a little larger on the picture than at the height of its middle
        EXPECT_EQ(PickedAt(PixelOf({1.9f, 0.0f, 0.0f})), "Egg");
        EXPECT_EQ(PickedAt(PixelOf({0.0f, 0.0f, 0.9f})), "Egg");
        EXPECT_EQ(PickedAt(PixelOf({0.0f, 0.0f, 1.2f})), "");
        EXPECT_EQ(PickedAt(PixelOf({1.8f, 0.0f, 0.8f})), "") << "the corner of the box around it";
        EXPECT_NEAR(DepthAt(kMiddle), 9.0f, kTolerance);
    }

    TEST_F(SpatialPickTest, TheNearestWinsAndATieGoesToTheFirst) {
        ASSERT_NO_FATAL_FAILURE(
            Load(Format("{}{}{}", MeshNode("Lower", {}, {2.0f, 0.5f, 2.0f}), MeshNode("Upper", {1.0f, 0.5f, 0.0f}, {2.0f, 0.5f, 2.0f}), MeshNode("Twin", {1.0f, 0.5f, 0.0f}, {2.0f, 0.5f, 2.0f}))));

        EXPECT_EQ(PickedAt(PixelOf({0.5f, 0.75f, 0.0f})), "Upper");
        EXPECT_EQ(PickedAt(PixelOf({-0.5f, 0.25f, 0.0f})), "Lower");
    }

    TEST_F(SpatialPickTest, ATurnedBoxIsHitAsItStandsAndNotByItsUprightBounds) {
        ASSERT_NO_FATAL_FAILURE(Load(MeshNode("Bar", {}, {4.0f, 1.0f, 1.0f})));
        Transform("Bar").SetRotation({0.0f, 0.38268343f, 0.0f, 0.92387953f});  // 45 degrees about Y: the long side runs toward +X and -Z

        EXPECT_EQ(PickedAt(PixelOf({1.3f, 0.5f, -1.3f})), "Bar");
        EXPECT_EQ(PickedAt(PixelOf({1.3f, 0.5f, 1.3f})), "");
    }

    TEST_F(SpatialPickTest, AParentsScaleGrowsTheChild) {
        ASSERT_NO_FATAL_FAILURE(Load(
            Format(R"(<node name="Parent"><components><component type="TransformComponent"/></components><children>{}</children></node>)", MeshNode("Child", {1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))));
        Transform("Parent").SetScale({3.0f, 3.0f, 3.0f});

        EXPECT_EQ(PickedAt(PixelOf({4.4f, 1.5f, 0.0f})), "Child");
        EXPECT_EQ(PickedAt(PixelOf({4.6f, 1.5f, 0.0f})), "");
        EXPECT_NEAR(DepthAt(PixelOf({3.0f, 1.5f, 0.0f})), 8.5f, kTolerance);
    }

    TEST_F(SpatialPickTest, DepthsOfDifferentScalesCompare) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", MeshNode("Big", {}, {1.0f, 1.0f, 1.0f}), MeshNode("Small", {0.0f, 6.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))));
        Transform("Big").SetScale({10.0f, 10.0f, 10.0f});
        Transform("Small").SetScale({0.1f, 0.1f, 0.1f});

        EXPECT_EQ(PickedAt(kMiddle), "Small");
        EXPECT_NEAR(DepthAt(kMiddle), 3.95f, kTolerance);
        EXPECT_EQ(PickedAt(PixelOf({1.0f, 5.0f, 0.0f})), "Big");
        EXPECT_NEAR(DepthAt(PixelOf({1.0f, 5.0f, 0.0f})), 5.0f, kTolerance);
    }

    TEST_F(SpatialPickTest, APlaneIsHitOnlyOnTheSideThatIsDrawn) {
        ASSERT_NO_FATAL_FAILURE(Load(MeshNode("Floor", {}, {2.0f, 0.0f, 2.0f}, "Plane")));
        const Quat upsideDown{1.0f, 0.0f, 0.0f, 0.0f};

        EXPECT_EQ(PickedAt(kMiddle), "Floor");
        EXPECT_NEAR(DepthAt(kMiddle), kEyeHeight, kTolerance);

        Transform("Floor").SetRotation(upsideDown);
        EXPECT_EQ(PickedAt(kMiddle), "");

        // A mirrored mesh has its winding turned over, so the other side is the drawn one
        Transform("Floor").SetScale({-1.0f, 1.0f, 1.0f});
        EXPECT_EQ(PickedAt(kMiddle), "Floor");
        Transform("Floor").SetRotation(Quat{});
        EXPECT_EQ(PickedAt(kMiddle), "");
    }

    TEST_F(SpatialPickTest, WhatIsNotBetweenThePlanesIsNotHit) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}{}{}", MeshNode("Behind", {0.0f, 12.0f, 0.0f}, {1.0f, 1.0f, 1.0f}), MeshNode("AroundTheEye", {0.0f, 10.0f, 0.0f}, {1.0f, 1.0f, 1.0f}),
                                            MeshNode("TooNear", {0.0f, 9.5f, 0.0f}, {0.4f, 0.4f, 0.4f}), MeshNode("TooFar", {0.0f, -45.0f, 0.0f}, {2.0f, 2.0f, 2.0f}),
                                            MeshNode("Within", {0.0f, -39.0f, 0.0f}, {2.0f, 2.0f, 2.0f}))));

        EXPECT_EQ(PickedAt(kMiddle), "Within");
        Node("Within").SetVisible(false);
        EXPECT_EQ(PickedAt(kMiddle), "");
    }

    TEST_F(SpatialPickTest, WhatIsNotShownCoversNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"({}<node name="Group"><components><component type="TransformComponent" y="3"/></components><children>{}</children></node>)",
                                            MeshNode("Base", {}, {2.0f, 2.0f, 2.0f}), MeshNode("Top", {}, {2.0f, 2.0f, 2.0f}))));
        MeshRendererComponent& mesh = Require(Node("Top").GetComponent<MeshRendererComponent>());
        ASSERT_EQ(PickedAt(kMiddle), "Top");

        mesh.SetEnabled(false);
        EXPECT_EQ(PickedAt(kMiddle), "Base");
        mesh.SetEnabled(true);

        Node("Top").SetVisible(false);
        EXPECT_EQ(PickedAt(kMiddle), "Base");
        Node("Top").SetVisible(true);

        Node("Group").SetVisible(false);
        EXPECT_EQ(PickedAt(kMiddle), "Base");
        Node("Group").SetVisible(true);

        Node("Group").SetEditorFlags(EditorFlags::Hidden);
        EXPECT_EQ(PickedAt(kMiddle), "Base");
    }

    TEST_F(SpatialPickTest, AMeshThatDrawsNothingIsNotHit) {
        ASSERT_NO_FATAL_FAILURE(Load(
            Format("{}{}{}", MeshNode("Base", {}, {2.0f, 2.0f, 2.0f}), MeshNode("NoSize", {0.0f, 3.0f, 0.0f}, {2.0f, 0.0f, 2.0f}), MeshNode("Flattened", {0.0f, 4.0f, 0.0f}, {2.0f, 2.0f, 2.0f}))));
        Transform("Flattened").SetScale({1.0f, 0.0f, 1.0f});

        EXPECT_EQ(PickedAt(kMiddle), "Base");
    }

    TEST_F(SpatialPickTest, NothingIsHitWithoutACameraBeforeADrawOrOffTheOutput) {
        const String tile = MeshNode("Tile", {}, {40.0f, 1.0f, 40.0f});
        ASSERT_NO_FATAL_FAILURE(LoadAsIs(tile));
        GetScene().Draw();
        EXPECT_EQ(PickedAt(kMiddle), "") << "no camera";

        ASSERT_NO_FATAL_FAILURE(LoadAsIs(Format("{}{}", kEye, tile)));
        EXPECT_EQ(PickedAt(kMiddle), "") << "the output of the scene is not known yet";

        GetScene().Draw();
        EXPECT_EQ(PickedAt(kMiddle), "Tile");
        EXPECT_EQ(PickedAt({-1.0f, kMiddle.y}), "");
        EXPECT_EQ(PickedAt({kMiddle.x, kOutput.y + 1.0f}), "");
    }

    TEST_F(SpatialPickTest, ASteadyPickAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", MeshNode("Tile", {}, {2.0f, 2.0f, 2.0f}, "RoundedBox"), MeshNode("Floor", {0.0f, -2.0f, 0.0f}, {9.0f, 0.0f, 9.0f}, "Plane"))));
        const auto round = [this] {
            EXPECT_TRUE(PickAt(kMiddle).has_value());
            EXPECT_TRUE(PickAt(PixelOf({3.0f, -2.0f, 0.0f})).has_value());
        };
        round();  // a transform makes what it keeps at its first read

        ExpectNoAllocations(round);
    }

    TEST_F(SpatialPickTest, APointOfTheCameraRayProjectsBackAndItsParameterIsTheViewDepth) {
        Camera3D camera;
        camera.position = {3.0f, 4.0f, 5.0f};
        camera.target = {1.0f, 0.0f, -2.0f};
        camera.fovYRadians = 1.0f;
        constexpr float kAspect = 1.7f;
        constexpr Vec2 kNdc{0.3f, -0.6f};

        const Ray3 ray = camera.MakeRay(kNdc, kAspect);

        for (const float depth : {2.0f, 7.0f}) {
            const Vec3 inView = camera.ViewMatrix().TransformPoint(ray.PointAt(depth));
            EXPECT_NEAR(-inView.z, depth, kTolerance);
            const Vec3 projected = camera.ProjectionMatrix(kAspect).TransformPoint(inView);
            EXPECT_NEAR(projected.x, kNdc.x, kTolerance);
            EXPECT_NEAR(projected.y, kNdc.y, kTolerance);
        }
    }

    TEST_F(SpatialPickTest, ARayEntersAnEllipsoidAtItsSurface) {
        constexpr Vec3 kHalf{3.0f, 2.0f, 1.0f};

        EXPECT_NEAR(Require(Ray3{{-10.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}}.EnterEllipsoid(kHalf)), 3.5f, kTolerance);
        EXPECT_NEAR(Require(Ray3{{0.0f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}}.EnterEllipsoid(kHalf)), 8.0f, kTolerance);
        // At half the x half axis the surface stands at the root of three quarters of the height
        EXPECT_NEAR(Require(Ray3{{1.5f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}}.EnterEllipsoid(kHalf)), 10.0f - 2.0f * std::sqrt(0.75f), kTolerance);
        EXPECT_FALSE((Ray3{{2.9f, 10.0f, 0.9f}, {0.0f, -1.0f, 0.0f}}.EnterEllipsoid(kHalf)).has_value());
        EXPECT_NEAR(Require(Ray3{{}, {1.0f, 0.0f, 0.0f}}.EnterEllipsoid(kHalf)), -3.0f, kTolerance) << "from inside";
        EXPECT_FALSE((Ray3{{10.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}}.EnterEllipsoid(kHalf)).has_value()) << "behind";
    }

    TEST_F(SpatialPickTest, ARayEntersABoxOrARectangleOnlyAheadOfIt) {
        const Vec3 halfCube{1.0f, 1.0f, 1.0f};
        const Ray3 along{{-3.0f, 0.5f, 0.0f}, {2.0f, 0.0f, 0.0f}};  // parallel to two pairs of sides

        EXPECT_EQ(along.EnterBox(halfCube), 1.0f);
        EXPECT_FALSE((Ray3{{-3.0f, 1.5f, 0.0f}, along.direction}.EnterBox(halfCube)));
        EXPECT_FALSE((Ray3{{3.0f, 0.5f, 0.0f}, along.direction}.EnterBox(halfCube))) << "the box is behind";
        EXPECT_EQ((Ray3{{0.0f, 0.0f, 0.0f}, along.direction}.EnterBox(halfCube)), -0.5f) << "from inside";

        const Vec3 rectangle{1.0f, 0.0f, 1.0f};
        EXPECT_EQ((Ray3{{0.5f, 4.0f, 0.5f}, {0.0f, -2.0f, 0.0f}}.EnterBox(rectangle)), 2.0f);
        EXPECT_FALSE((Ray3{{1.5f, 4.0f, 0.5f}, {0.0f, -2.0f, 0.0f}}.EnterBox(rectangle)));
    }

}  // namespace BECore::Tests
