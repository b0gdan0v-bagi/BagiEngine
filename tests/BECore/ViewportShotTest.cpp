// The shot of `viewport_screenshot`: what its parameters refuse, what the call leaves in the Viewport's slot, and the pass that draws it and clears what it set.

#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Widgets/Viewport/ViewportCapture.h>
#include <Widgets/Viewport/ViewportControl.h>
#include <Widgets/Viewport/ViewportToolbarState.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kWorld = R"(<SceneManager><scenes><scene type="Scene" name="Table"><nodes>
            <node name="Eye"><components><component type="TransformComponent" z="10"/><component type="Camera3DComponent" nearPlane="1" farPlane="50"/></components></node>
            <node name="Cube"><components><component type="TransformComponent" x="3"/><component type="MeshRendererComponent" shape="Box"><size x="2" y="2" z="2"/></component></components></node>
            <node name="Card"><components><component type="TransformComponent" x="100" y="200"/><component type="RectComponent" width="40" height="20"/></components></node>
            <node name="Empty"><components><component type="TransformComponent"/></components></node>
        </nodes></scene></scenes></SceneManager>)";

        class Target final : public IRenderTarget {
        public:
            uint32_t GetWidth() const override {
                return 64;
            }
            uint32_t GetHeight() const override {
                return 32;
            }
            ColorFormat GetColorFormat() const override {
                return ColorFormat::Output;
            }
            void* GetImGuiTextureId() const override {
                return nullptr;
            }
        };

        class ShotRenderer final : public RecordingRenderer {
        public:
            IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t, uint32_t) override {
                return New<Target>();
            }

            void RequestTargetCapture(IntrusivePtr<IRenderTarget>, CaptureCallback) override {
                ++requests;
            }

            int requests = 0;
        };

        /// Keeps the override its scene was drawn with
        class OverrideProbe final : public SceneSystem {
        public:
            explicit OverrideProbe(Scene& scene) : _scene(scene) {}

            void DrawOverlay(IRenderer&) override {
                seen = _scene.GetShotOverride();
            }

            Scene::ShotOverride seen;

        private:
            Scene& _scene;
        };

    }  // namespace

    class ViewportControlShotTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<ShotRenderer>();
            _renderer->width = 800.0f;
            _renderer->height = 400.0f;
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kWorld));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            _manager->SetActiveScene("Table"_intern);
            RegisterViewportControl(_service, _slot);
        }

        void TearDown() override {
            UnregisterViewportControl(_service);
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        void Post(StringView params) {
            _reply = ControlReply();
            _slot.Refuse("the next call");
            _service.EndFrame();
            _service.Post(MakeRequestText(1, "viewport_screenshot", params), [this](const String& text) { _reply = ControlReply(StringView(text)); });
            _service.Drain();
        }

        Scene& GetScene() {
            return Require(_manager->GetActiveScene());
        }

        void Draw() {
            DrawViewportShot(*_renderer, _slot, ViewportToolbarRegistry::GetInstance().GetOrDefault(), {.width = 800, .height = 400});
        }

        IntrusivePtr<ShotRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
        ControlService _service;
        ViewportCaptureSlot _slot;
        ControlReply _reply;
    };

    TEST_F(ViewportControlShotTest, ParametersThatDoNotGoTogetherOrFrameNothingAreRefused) {
        for (const StringView params :
             {R"({"position":[1,2,3]})", R"({"target":[1,2,3]})", R"({"position":[1,2,3],"target":[0,0,0],"node":"Cube"})", R"({"view":"top"})", R"({"node":"Empty"})",
              R"({"node":"Cube","view":"below"})", R"({"node":"Card","view":"top"})", R"({"position":[1,2],"target":[0,0,0]})", R"({"position":[1,2,3],"target":[1,2,3]})", R"({"ui":1})"}) {
            Post(params);

            EXPECT_EQ(_reply.ErrorCode(), "invalid_params") << params.data();
            EXPECT_FALSE(_slot.IsWaiting()) << params.data();
        }
    }

    TEST_F(ViewportControlShotTest, A3DCameraForASceneWithNothing3DIsRefused) {
        GetScene().GetRootNode().GetChildren()[1]->SetVisible(false);

        Post(R"({"position":[0,0,9],"target":[0,0,0]})");

        EXPECT_EQ(_reply.ErrorCode(), "invalid_params");
    }

    TEST_F(ViewportControlShotTest, ACallWithNoneOfTheNewMembersLeavesThePictureToTheViewportsPass) {
        Post(R"({"ui":true})");

        ASSERT_TRUE(_slot.IsWaiting());
        EXPECT_FALSE(_slot.GetShot().has_value());
    }

    TEST_F(ViewportControlShotTest, TheRequestCarriesTheShot) {
        Post(R"({"node":"Card","ui":false})");

        ASSERT_TRUE(_slot.GetShot().has_value());
        EXPECT_TRUE(_slot.GetShot()->hideUI);
        ASSERT_TRUE(_slot.GetShot()->frame2D.has_value());
        EXPECT_EQ(_slot.GetShot()->frame2D->w, 40.0f);
        EXPECT_FALSE(_slot.GetShot()->Is3D());

        Post(R"({"node":"Cube","view":"right"})");

        ASSERT_TRUE(_slot.GetShot().has_value());
        EXPECT_EQ(_slot.GetShot()->view, FramingView::Right);
        EXPECT_EQ(_slot.GetShot()->bounds.min.x, 2.0f);
        EXPECT_EQ(_slot.GetShot()->bounds.max.x, 4.0f);
    }

    TEST_F(ViewportControlShotTest, ThePassSetsTheOverridesForItsDrawAloneAndLeavesTheSceneAsItWas) {
        OverrideProbe& probe = GetScene().GetOrMakeSystem<OverrideProbe>();
        Post(R"({"position":[0,0,9],"target":[0,0,0],"ui":false})");

        Draw();

        ASSERT_TRUE(probe.seen.eye.has_value());
        EXPECT_EQ(probe.seen.eye->position.z, 9.0f);
        EXPECT_TRUE(probe.seen.hideScreenUI);
        EXPECT_FALSE(GetScene().GetShotOverride().eye.has_value());
        EXPECT_FALSE(GetScene().GetShotOverride().hideScreenUI);
        EXPECT_EQ(GetScene().GetRootNode().GetChildren().size(), 4u);
        EXPECT_EQ(_renderer->requests, 1);
        EXPECT_FALSE(_slot.IsWaiting());
    }

    TEST_F(ViewportControlShotTest, AShotsEyeIsThePassOfThe3DAndCutsItsHistoryOnBothSides) {
        SceneSpatialSystem* const found = GetScene().FindSystem<SceneSpatialSystem>();
        ASSERT_NE(found, nullptr);
        SceneSpatialSystem& spatial = *found;
        _renderer->SetGpuDevice(New<RecordingGpuDevice>());
        ASSERT_TRUE(spatial.Fill(*_renderer));
        const uint64_t before = spatial.GetFilledScene().temporal.cut;

        Camera3D eye;
        eye.position = {0.0f, 8.0f, 0.0f};
        GetScene().SetShotOverride({.eye = eye});
        ASSERT_TRUE(spatial.Fill(*_renderer));
        const uint64_t shot = spatial.GetFilledScene().temporal.cut;
        EXPECT_EQ(spatial.GetFilledScene().camera.position.y, 8.0f);

        GetScene().SetShotOverride({});
        ASSERT_TRUE(spatial.Fill(*_renderer));

        EXPECT_NE(shot, before);
        EXPECT_NE(spatial.GetFilledScene().temporal.cut, shot);
        EXPECT_EQ(spatial.GetFilledScene().camera.position.y, 0.0f);
    }

    TEST_F(ViewportControlShotTest, AFramedRectIsInTheMiddleOfThe2DPicture) {
        GetScene().SetShotOverride({.frame2D = Rect{100.0f, 200.0f, 40.0f, 20.0f}});

        GetScene().Draw();

        const ViewTransform& view = GetScene().GetViewTransform();
        const Rect shown = view.ToOutput(100.0f, 200.0f, 40.0f, 20.0f);
        EXPECT_NEAR(shown.x + shown.w * 0.5f, 400.0f, 0.5f);
        EXPECT_NEAR(shown.y + shown.h * 0.5f, 200.0f, 0.5f);
        EXPECT_GT(view.scale, 1.0f);
        GetScene().SetShotOverride({});
    }

}  // namespace BECore::Tests
