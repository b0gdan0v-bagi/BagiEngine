#pragma once

// What the suites of the screens of the telemetry share: a scene with the screen, drawn into a renderer of the suite, on the channel of the engine with a transport that sends nothing

#include <BECore/Scene/Scene.h>
#include <BECore/TelemetryTestSupport.h>
#include <Common/UIScreenTestSupport.h>
#include <Events/InputEvents.h>
#include <Events/RenderEvents.h>

namespace BECore::Tests {

    /// @p TRenderer is the RecordingRenderer of the suite, which answers a capture request its own way
    template <typename TRenderer>
    class TelemetryScreenFixture : public UISceneFixture {
    protected:
        static constexpr float kOutputWidth = 1280.0f;
        static constexpr float kOutputHeight = 720.0f;

        static TelemetryTestClock& Clock() {
            static TelemetryTestClock clock;  // the channel is the engine's and outlives the test
            return clock;
        }

        static Telemetry& Channel() {
            return CoreManager::GetTelemetry();
        }

        /// The first part of SetUp(): the table of strings, the renderer of the output size and the channel open. The suite then sets the channel as its cases need it
        void OpenChannel(StringView strings) {
            UISceneFixture::SetUp();
            auto config = XmlConfig::Create();
            ASSERT_TRUE(config.LoadFromString(strings));
            ASSERT_TRUE(CoreManager::GetUIStrings().LoadFromXml(config.GetRoot()).empty());

            _capturing = New<TRenderer>();
            _renderer = _capturing;
            _renderer->width = kOutputWidth;
            _renderer->height = kOutputHeight;
            CoreManager::GetRendererManager().SetRenderer(_renderer);

            Channel().Open(MakeTelemetryOptions(Clock()));
        }

        /// The last part of SetUp(): the scene `Main` of @p sceneXml on screen
        void ShowScene(StringView sceneXml) {
            ASSERT_NO_FATAL_FAILURE(LoadScene(sceneXml));
            EngineEnvironment::UseSceneManager(_manager);
            _manager->SetActiveScene("Main"_intern);
        }

        void TearDown() override {
            Telemetry& telemetry = Channel();
            telemetry.Close();
            telemetry.SetTransport(nullptr);
            RestoreChannel(telemetry);
            EngineEnvironment::UseSceneManager({});
            _capturing.Reset();
            UISceneFixture::TearDown();
        }

        /// Gives back what the suite has set on the closed channel
        virtual void RestoreChannel(Telemetry& telemetry) = 0;

        /// One frame of the program: its start, the update, then the draw of the active scene
        void Frame() {
            RenderEvents::NewFrameEvent::Emit();
            _manager->UpdateAll();
            _renderer->ClearCalls();
            _manager->DrawAll();
        }

        static void Emit(PoolString action) {
            InputEvents::ActionEvent::Emit(action, PoolString{});
        }

        bool IsShown() const {
            return _canvas->_visible;
        }

        /// A press and a release of the left button at the centre of the element
        void PressElement(const char* name) const {
            const Rect rect = El(name).rect;
            const float x = rect.x + rect.w * 0.5f;
            const float y = rect.y + rect.h * 0.5f;
            EXPECT_TRUE(CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true))) << name;
            CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false));
        }

        IntrusivePtr<TRenderer> _capturing;
        FakeTelemetryTransport* _transport = nullptr;
    };

}  // namespace BECore::Tests
