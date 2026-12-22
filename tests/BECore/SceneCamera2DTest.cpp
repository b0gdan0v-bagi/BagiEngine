#include "SceneCamera2DTest.h"

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputControl.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/Camera2DComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/UIInputEvents.h>
#include <Generated/SceneCamera2DTest.gen.hpp>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    void Camera2DProbe::OnDraw() {
        if (const IntrusivePtr<IRenderer> renderer = CoreManager::GetRenderer()) {
            seen = renderer->GetViewTransform();
        }
    }

    namespace {

        // The 400 x 200 view of "Fit" is shown at 2x with a 100 px bar above in the 800 x 600 output. The camera looks at (300, 150) at 2x, so
        // the Marker, centered there, is drawn at (360, 260, 80, 80) and would be at (580, 380, 40, 40) without the camera
        constexpr const char* kScenesXml = R"(<SceneManager><scenes>
  <scene type="Scene" name="Fit" viewWidth="400" viewHeight="200"><nodes>
    <node name="Camera"><components>
      <component type="TransformComponent" x="300" y="150"/>
      <component type="Camera2DComponent" zoom="2"/>
    </components></node>
    <node name="Marker" layer="1"><components>
      <component type="TransformComponent" x="290" y="140"/>
      <component type="RectComponent" width="20" height="20"/>
      <component type="QuadRendererComponent"/>
      <component type="ClickableComponent" actionName="CameraMarker"/>
      <component type="Camera2DProbe"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Pixels"><nodes>
    <node name="Camera"><components>
      <component type="TransformComponent" x="300" y="150"/>
      <component type="Camera2DComponent" zoom="2"/>
    </components></node>
    <node name="Marker"><components>
      <component type="TransformComponent" x="290" y="140"/>
      <component type="RectComponent" width="20" height="20"/>
      <component type="QuadRendererComponent"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Variants" viewWidth="1280" viewHeight="720">
    <viewVariants><view name="Portrait" when="orientation:portrait" width="720" height="1280"/></viewVariants>
    <nodes>
      <node name="Camera"><components>
        <component type="TransformComponent" x="300" y="150"/>
        <component type="Camera2DComponent" zoom="2"/>
      </components></node>
      <node name="Marker"><components>
        <component type="TransformComponent" x="290" y="140"/>
        <component type="RectComponent" width="20" height="20"/>
        <component type="QuadRendererComponent"/>
      </components></node>
    </nodes>
  </scene>
  <scene type="Scene" name="Rig" viewWidth="400" viewHeight="200"><nodes>
    <node name="Rig"><components>
      <component type="TransformComponent" x="100" y="100"/>
    </components><children>
      <node name="Camera"><components>
        <component type="TransformComponent" x="10" y="20"/>
        <component type="RectComponent" width="50" height="50"/>
        <component type="Camera2DComponent"/>
      </components></node>
    </children></node>
  </nodes></scene>
  <scene type="Scene" name="Two" viewWidth="400" viewHeight="200"><nodes>
    <node name="Loose"><components>
      <component type="Camera2DComponent" zoom="5"/>
    </components></node>
    <node name="First"><components>
      <component type="TransformComponent" x="300" y="150"/>
      <component type="Camera2DComponent" zoom="2"/>
    </components></node>
    <node name="Second"><components>
      <component type="TransformComponent" x="100" y="50"/>
      <component type="Camera2DComponent" zoom="3"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Far"><nodes>
    <node name="Camera"><components>
      <component type="TransformComponent" x="2000" y="2000"/>
      <component type="Camera2DComponent"/>
    </components></node>
    <node name="Seen"><components>
      <component type="TransformComponent" x="1990" y="1990"/>
      <component type="RectComponent" width="20" height="20"/>
      <component type="QuadRendererComponent"/>
    </components></node>
    <node name="Left"><components>
      <component type="TransformComponent" x="10" y="10"/>
      <component type="RectComponent" width="20" height="20"/>
      <component type="QuadRendererComponent"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Canvases" viewWidth="400" viewHeight="200"><nodes>
    <node name="Camera"><components>
      <component type="TransformComponent" x="300" y="150"/>
      <component type="Camera2DComponent" zoom="2"/>
    </components></node>
    <node name="World" layer="1"><components>
      <component type="TransformComponent" x="290" y="140"/>
      <component type="RectComponent" width="20" height="20"/>
      <component type="UICanvasComponent" space="World">
        <elements>
          <element type="UIElement" name="Go" width="20" height="20"><components><component type="UIInputClicker" action="WorldPressed"/></components></element>
        </elements>
      </component>
    </components></node>
    <node name="Hud" layer="2"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Menu" width="50" height="50"><components><component type="UIInputClicker" action="HudPressed"/></components></element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Clipped" viewWidth="400" viewHeight="200"><nodes>
    <node name="Camera"><components>
      <component type="TransformComponent" x="300" y="150"/>
      <component type="Camera2DComponent" zoom="2"/>
    </components></node>
    <node name="Clipper"><components>
      <component type="TransformComponent" x="290" y="140"/>
      <component type="RectComponent" width="10" height="10"/>
      <component type="ClipRectComponent"/>
    </components><children>
      <node name="Inside" layer="1"><components>
        <component type="TransformComponent" x="0" y="0"/>
        <component type="RectComponent" width="20" height="20"/>
        <component type="QuadRendererComponent"/>
      </components></node>
    </children></node>
  </nodes></scene>
</scenes></SceneManager>)";

        void Click(float x, float y) {
            CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true));
            CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false));
        }

        void ExpectRect(const Rect& rect, float x, float y, float w, float h) {
            EXPECT_NEAR(rect.x, x, 1e-3f);
            EXPECT_NEAR(rect.y, y, 1e-3f);
            EXPECT_NEAR(rect.w, w, 1e-3f);
            EXPECT_NEAR(rect.h, h, 1e-3f);
        }

    }  // namespace

    class SceneCamera2DTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<RecordingRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);

            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kScenesXml));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
        }

        void TearDown() override {
            CoreManager::GetPlaySession().Reset();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        Scene& Show(PoolString name) {
            _manager->SetActiveScene(name);
            Draw();
            return Require(_manager->GetSceneByName(name));
        }

        void Draw() {
            _renderer->ClearCalls();
            _manager->DrawAll();
        }

        static SceneNode& Node(Scene& scene, StringView name) {
            return Require(FindNodeBelow(scene.GetRootNode(), name));
        }

        static Camera2DComponent& CameraOf(Scene& scene, StringView node) {
            return Require(Node(scene, node).GetComponent<Camera2DComponent>());
        }

        static TransformComponent& TransformOf(Scene& scene, StringView node) {
            return Require(Node(scene, node).GetComponent<TransformComponent>());
        }

        /// The rect drawn by the only quad of the last pass
        Rect TheOnlyQuad() const {
            EXPECT_EQ(_renderer->calls.size(), 1u);
            return _renderer->calls.empty() ? Rect{} : _renderer->calls.front().rect;
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SceneCamera2DTest, AMovedAndZoomedCameraMapsWhatTheSceneDraws) {
        Scene& scene = Show("Fit"_intern);

        ExpectRect(TheOnlyQuad(), 360.0f, 260.0f, 80.0f, 80.0f);
        const ViewTransform drawn = Require(Node(scene, "Marker").GetComponent<Camera2DProbe>()).seen;
        EXPECT_EQ(drawn, scene.GetViewTransform());
        EXPECT_EQ(_renderer->GetViewTransform(), ViewTransform{}) << "nothing leaks out of the draw pass";
        EXPECT_EQ(scene.GetCameraTransform(), ViewTransform::Camera(300.0f, 150.0f, 2.0f, 400.0f, 200.0f));
        EXPECT_FLOAT_EQ(scene.ScreenToSceneX(400.0f), 300.0f);
        EXPECT_FLOAT_EQ(scene.ScreenToSceneY(300.0f), 150.0f);
    }

    TEST_F(SceneCamera2DTest, WithoutAViewSizeTheViewOfTheCameraIsTheOutput) {
        Show("Pixels"_intern);

        ExpectRect(TheOnlyQuad(), 380.0f, 280.0f, 40.0f, 40.0f);
    }

    TEST_F(SceneCamera2DTest, TheCameraCentresOnTheActiveViewVariant) {
        _renderer->width = 600.0f;
        _renderer->height = 800.0f;
        Show("Variants"_intern);

        // The 720 x 1280 variant is shown at 0.625x: the point the camera looks at is at the middle of the output
        ExpectRect(TheOnlyQuad(), 287.5f, 387.5f, 25.0f, 25.0f);
    }

    TEST_F(SceneCamera2DTest, ACameraFollowsItsParentAndIgnoresItsOwnTurnAndScale) {
        Scene& scene = Show("Rig"_intern);
        EXPECT_EQ(scene.GetCameraTransform(), ViewTransform::Camera(110.0f, 120.0f, 1.0f, 400.0f, 200.0f));

        TransformOf(scene, "Camera").SetScale2D({3.0f, 2.0f});
        TransformOf(scene, "Camera").SetRotation(Quat::FromAxisAngle({0.0f, 0.0f, 1.0f}, 1.0f));
        Draw();
        EXPECT_EQ(scene.GetCameraTransform(), ViewTransform::Camera(110.0f, 120.0f, 1.0f, 400.0f, 200.0f));

        MoveToX(TransformOf(scene, "Rig"), 150.0f);
        Draw();
        EXPECT_EQ(scene.GetCameraTransform(), ViewTransform::Camera(160.0f, 120.0f, 1.0f, 400.0f, 200.0f));

        TransformOf(scene, "Rig").SetScale2D({2.0f, 2.0f});
        Draw();
        EXPECT_EQ(scene.GetCameraTransform(), ViewTransform::Camera(170.0f, 140.0f, 1.0f, 400.0f, 200.0f));
    }

    TEST_F(SceneCamera2DTest, TheFirstShownCameraWithATransformWins) {
        Scene& scene = Show("Two"_intern);
        const ViewTransform first = ViewTransform::Camera(300.0f, 150.0f, 2.0f, 400.0f, 200.0f);
        const ViewTransform second = ViewTransform::Camera(100.0f, 50.0f, 3.0f, 400.0f, 200.0f);
        const auto picked = [&] {
            Draw();
            return scene.GetCameraTransform();
        };
        EXPECT_EQ(picked(), first);

        CameraOf(scene, "First").SetEnabled(false);
        EXPECT_EQ(picked(), second);
        CameraOf(scene, "First").SetEnabled(true);
        EXPECT_EQ(picked(), first);

        Node(scene, "First").SetVisible(false);
        EXPECT_EQ(picked(), second);
        Node(scene, "First").SetVisible(true);

        Node(scene, "First").SetEditorFlags(EditorFlags::Hidden);
        EXPECT_EQ(picked(), second);
        Node(scene, "First").SetEditorFlags(EditorFlags::None);

        Node(scene, "First").RemoveComponent("Camera2DComponent"_intern);
        EXPECT_EQ(picked(), second);

        Node(scene, "Second").RemoveComponent("Camera2DComponent"_intern);
        EXPECT_EQ(picked(), ViewTransform{}) << "a camera without a transform is none";
    }

    TEST_F(SceneCamera2DTest, AZoomThatCannotBeShownIsReplacedOrHeldWithinItsLimits) {
        Scene& scene = Show("Fit"_intern);
        Camera2DComponent& camera = CameraOf(scene, "Camera");
        const auto zoomOf = [&](float zoom) {
            camera._zoom = zoom;
            Draw();
            return scene.GetCameraTransform().scale;
        };

        EXPECT_EQ(zoomOf(0.0f), 1.0f);
        EXPECT_EQ(zoomOf(-3.0f), 1.0f);
        EXPECT_EQ(zoomOf(std::numeric_limits<float>::quiet_NaN()), 1.0f);
        EXPECT_EQ(zoomOf(std::numeric_limits<float>::infinity()), 1.0f);
        EXPECT_EQ(zoomOf(1e-5f), Camera2DComponent::kMinZoom);
        EXPECT_EQ(zoomOf(1e5f), Camera2DComponent::kMaxZoom);
    }

    TEST_F(SceneCamera2DTest, APlaceThatIsNotFiniteIsNoCamera) {
        Scene& scene = Show("Fit"_intern);
        MoveToX(TransformOf(scene, "Camera"), std::numeric_limits<float>::quiet_NaN());
        Draw();

        EXPECT_EQ(scene.GetCameraTransform(), ViewTransform{});
        ExpectRect(TheOnlyQuad(), 580.0f, 380.0f, 40.0f, 40.0f);
    }

    TEST_F(SceneCamera2DTest, AnIgnoredCameraLeavesTheFitAloneFromTheNextDrawOn) {
        Scene& scene = Show("Fit"_intern);
        scene.SetCamera2DIgnored(true);
        EXPECT_NE(scene.GetCameraTransform(), ViewTransform{}) << "it speaks of the last draw";

        Draw();
        EXPECT_EQ(scene.GetCameraTransform(), ViewTransform{});
        EXPECT_EQ(scene.GetViewTransform(), ViewTransform::Fit(400.0f, 200.0f, 800.0f, 600.0f));
        ExpectRect(TheOnlyQuad(), 580.0f, 380.0f, 40.0f, 40.0f);

        scene.SetCamera2DIgnored(false);
        Draw();
        ExpectRect(TheOnlyQuad(), 360.0f, 260.0f, 80.0f, 80.0f);
    }

    TEST_F(SceneCamera2DTest, ATargetIsHitWhereTheCameraShowsIt) {
        Scene& scene = Show("Fit"_intern);
        ActionLog actions;

        PressLeftAt(600.0f, 400.0f);  // where the Marker would be without the camera
        EXPECT_EQ(actions.Total(), 0u);
        EXPECT_EQ(ScenePick::PickAt(scene, 600.0f, 400.0f).node, nullptr);

        PressLeftAt(400.0f, 300.0f);
        ASSERT_EQ(actions.Total(), 1u);
        EXPECT_EQ(actions.ActionAt(0), "CameraMarker"_intern);
        EXPECT_EQ(ScenePick::PickAt(scene, 400.0f, 300.0f).node, &Node(scene, "Marker"));
    }

    TEST_F(SceneCamera2DTest, ASceneUnitClickGoesThroughTheCamera) {
        Show("Fit"_intern);
        ActionLog actions;
        ControlService service;
        RegisterInputControl(service);

        const ControlReply response = CallControlText(service, 1, "click_at", R"({"x":300.0,"y":150.0,"space":"scene"})");

        ASSERT_TRUE(response.IsOk());
        EXPECT_EQ(actions.Count("CameraMarker"), 1u);
        EXPECT_NEAR(MemberOf(response.Result(), "outputX").AsDouble().value_or(0.0), 400.0, 1e-3);
        EXPECT_NEAR(MemberOf(response.Result(), "outputY").AsDouble().value_or(0.0), 300.0, 1e-3);
    }

    TEST_F(SceneCamera2DTest, AWorldCanvasIsClickedWhereTheCameraShowsItAndAScreenCanvasStays) {
        Scene& scene = Show("Canvases"_intern);
        ActionLog actions;

        Click(600.0f, 400.0f);  // where the world button would be without the camera
        EXPECT_EQ(actions.Total(), 0u);
        Click(400.0f, 300.0f);
        EXPECT_EQ(actions.Count("WorldPressed"), 1u);
        Click(25.0f, 25.0f);
        EXPECT_EQ(actions.Count("HudPressed"), 1u);

        // A camera that scrolled by 50 units: the button is 200 px to the left, the HUD where it was
        MoveToX(TransformOf(scene, "Camera"), 350.0f);
        Draw();
        Click(200.0f, 300.0f);
        EXPECT_EQ(actions.Count("WorldPressed"), 2u);
        Click(25.0f, 25.0f);
        EXPECT_EQ(actions.Count("HudPressed"), 2u);
    }

    TEST_F(SceneCamera2DTest, CullingFollowsTheCamera) {
        Show("Far"_intern);

        // Only the quad the camera looks at is drawn, at the middle of the output; the one in the default view is left
        ExpectRect(TheOnlyQuad(), 390.0f, 290.0f, 20.0f, 20.0f);
    }

    TEST_F(SceneCamera2DTest, AClipRectFollowsTheCamera) {
        Show("Clipped"_intern);

        ASSERT_EQ(_renderer->calls.size(), 1u);
        ExpectRect(Require(_renderer->calls.front().clip), 360.0f, 260.0f, 40.0f, 40.0f);
    }

}  // namespace BECore::Tests
