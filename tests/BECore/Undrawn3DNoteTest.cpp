// What a run with no 3D says of the 3D it leaves out: the note of `play` and of the pictures, the fields of `status` and the one log line.

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/PlayControl.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Widgets/Viewport/ViewportCapture.h>
#include <Widgets/Viewport/ViewportControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Space"><nodes>
    <node name="Eye"><components><component type="TransformComponent" z="8"/><component type="Camera3DComponent"/></components></node>
    <node name="Box"><components><component type="MeshRendererComponent"/></components></node>
  </nodes></scene>
  <scene type="Scene" name="Sparks"><nodes>
    <node name="Sparks"><components><component type="ParticleEmitter3DComponent"/></components></node>
  </nodes></scene>
  <scene type="Scene" name="Flat"><nodes>
    <node name="Quad"><components>
      <component type="TransformComponent"/><component type="RectComponent" width="10" height="10"/><component type="QuadRendererComponent"/>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Unseen"><nodes>
    <node name="Off"><components><component type="MeshRendererComponent" enabled="false"/></components></node>
    <node name="NoModel"><components><component type="ModelRendererComponent"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        class Undrawn3DNoteTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _renderer = New<RecordingRenderer>();
                CoreManager::GetRendererManager().SetRenderer(_renderer);
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScenesXml));
                _scenes = New<SceneManager>();
                _scenes->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _scenes->Initialize();
                EngineEnvironment::UseSceneManager(_scenes);
                CoreManager::GetPlaySession().Reset();

                RegisterControlBuiltins(_service);
                RegisterPlayControl(_service, CoreManager::GetPlaySession(), CoreManager::GetTime(), [] { return RunMode::Editor; });
                RegisterViewportControl(_service, _slot);
            }

            void TearDown() override {
                UnregisterViewportControl(_service);
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
            }

            void GiveADevice() {
                _renderer->SetGpuDevice(New<RecordingGpuDevice>());
            }

            Optional<String> NoteOf(StringView scene) const {
                return MakeUndrawn3DNote(*_renderer, *_scenes->GetSceneByName(PoolString::Intern(scene)));
            }

            ControlReply Call(StringView method) {
                return CallControlText(_service, ++_lastId, method);
            }

            /// `viewport_screenshot` through the pass that takes it and the end of its frame
            ControlReply Picture() {
                ControlReply reply;
                _service.Post(MakeRequestText(++_lastId, "viewport_screenshot"), [&reply](const String& text) { reply = ControlReply(StringView(text)); });
                _service.Drain();
                CaptureCallback onImage = _slot.Take();
                EXPECT_TRUE(static_cast<bool>(onImage));
                if (onImage) {
                    PixelBuffer image;
                    image.width = 1;
                    image.height = 1;
                    image.rgba.assign(4, 255);
                    onImage(std::move(image));
                }
                _service.EndFrame();
                return reply;
            }

            static bool HasNote(const ControlReply& reply) {
                return static_cast<bool>(reply.Result().Find("note"));
            }

            IntrusivePtr<RecordingRenderer> _renderer;
            IntrusivePtr<SceneManager> _scenes;
            ControlService _service;
            ViewportCaptureSlot _slot;
            int64_t _lastId = 0;
        };

    }  // namespace

    TEST_F(Undrawn3DNoteTest, OnlyWhatANoDeviceRendererLeavesOutIsNoted) {
        const Optional<String> boxes = NoteOf("Space");
        ASSERT_TRUE(boxes.has_value());
        EXPECT_NE(boxes->find("'Space'"), String::npos) << boxes->c_str();
        EXPECT_NE(boxes->find("--control --hidden-window --backend=vulkan"), String::npos) << boxes->c_str();
        EXPECT_TRUE(NoteOf("Sparks").has_value());
        EXPECT_FALSE(NoteOf("Flat").has_value());
        EXPECT_FALSE(NoteOf("Unseen").has_value()) << "a disabled mesh and a model renderer with no model draw nothing anywhere";

        GiveADevice();

        EXPECT_FALSE(NoteOf("Space").has_value());
        EXPECT_FALSE(NoteOf("Sparks").has_value());
    }

    TEST_F(Undrawn3DNoteTest, StatusPlayAndThePictureSayThatNoThreeDIsDrawn) {
        const ControlReply status = Call("status");

        EXPECT_EQ(BoolOf(status.Result(), "draws3D"), false);
        EXPECT_EQ(StringOf(status.Result(), "renderer"), String(_renderer->GetTypeMeta().typeName));
        EXPECT_TRUE(HasNote(Call("play")));
        EXPECT_FALSE(HasNote(Call("stop")));
        EXPECT_TRUE(HasNote(Picture()));
    }

    TEST_F(Undrawn3DNoteTest, ARendererWithADeviceSaysNothing) {
        GiveADevice();

        EXPECT_EQ(BoolOf(Call("status").Result(), "draws3D"), true);
        const ControlReply played = Call("play");
        ASSERT_TRUE(played.IsOk()) << played.ErrorMessage().c_str();
        EXPECT_FALSE(HasNote(played));
        const ControlReply picture = Picture();
        ASSERT_TRUE(picture.IsOk()) << picture.ErrorMessage().c_str();
        EXPECT_FALSE(HasNote(picture));
    }

    TEST_F(Undrawn3DNoteTest, TheLogLineSaysOnceThatItCannotDraw) {
        LogRecorder log;

        _scenes->GetActiveScene()->Draw();
        LogEvent::Flush();

        const Vector<String> lines = log.Messages(LogLevel::Error, {"cannot draw in 3D"});
        ASSERT_EQ(lines.size(), 1u);
        EXPECT_EQ(lines.front().find("cannot draw in 3D"), lines.front().rfind("cannot draw in 3D")) << lines.front().c_str();
    }

}  // namespace BECore::Tests
