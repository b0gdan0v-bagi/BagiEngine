// The editor while a field of the game holds the text focus: the Viewport and the editor's hotkeys, drawn in an ImGui context with no backend and keyboard navigation on.

#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/PlayPause.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/RecordingTextHandler.h>
#include <Common/RecordingTextWindow.h>
#include <Common/Require.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/HotkeyDispatch.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <Widgets/Viewport/ViewportWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr const char* kViewport = "Viewport";
        constexpr const char* kOtherWindow = "Other";

        class ImageTarget final : public IRenderTarget {
        public:
            ImageTarget(uint32_t width, uint32_t height) : _width(width), _height(height) {}

            uint32_t GetWidth() const override {
                return _width;
            }

            uint32_t GetHeight() const override {
                return _height;
            }
            ColorFormat GetColorFormat() const override {
                return ColorFormat::Output;
            }

            void* GetImGuiTextureId() const override {
                return const_cast<ImageTarget*>(this);
            }

        private:
            uint32_t _width;
            uint32_t _height;
        };

        class TargetRenderer final : public RecordingRenderer {
        public:
            IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override {
                return New<ImageTarget>(width, height);
            }
        };

        /// The commands the hotkeys ran
        class CommandRecorder : public SubscriptionHolder {
        public:
            CommandRecorder() {
                Subscribe<EditorCommandEvent, &CommandRecorder::OnCommand>(this);
            }

            Vector<PoolString> commands;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                commands.push_back(event.commandId);
            }
        };

    }  // namespace

    class ViewportTextInputTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetRendererManager().SetRenderer(New<TargetRenderer>());
            _window = New<RecordingTextWindow>();
            CoreManager::GetMainWindowManager().SetMainWindow(_window);
            _scenes = New<SceneManager>();
            EngineEnvironment::UseSceneManager(_scenes);

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            io.ConfigMacOSXBehaviors = false;  // ImGuiMod_Ctrl of a key event stays Ctrl on every platform

            _viewport = New<ViewportWidget>();
            XmlDeserializer widgetConfig;
            ASSERT_TRUE(_viewport->Initialize(widgetConfig));
            CoreManager::GetPlaySession().BeginEditing();  // no game that the keys could be for
        }

        void TearDown() override {
            CoreManager::GetUIInput().GetTextInput().Release(_field);
            _viewport.Reset();
            ImGui::DestroyContext();
            CoreManager::GetPause().SetPaused(false);
            CoreManager::GetPlaySession().Reset();
            EngineEnvironment::UseSceneManager({});
            _scenes.Reset();
            CoreManager::GetMainWindowManager().SetMainWindow(IntrusivePtr<IMainWindow>());
            CoreManager::GetRendererManager().SetRenderer({});
        }

        /// Frames in which the window @p focused has ImGui's focus
        void Frames(const char* focused) {
            for (int i = 0; i < kSettleFrames; ++i) {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                _viewport->Update();
                ImGui::Begin(kOtherWindow);
                DispatchEditorHotkeys(_hotkeys);
                ImGui::End();
                ImGui::SetWindowFocus(focused);
                ImGui::Render();
            }
        }

        /// Presses and releases the chord of edit.undo while the window @p focused has ImGui's focus
        void PressUndo(const char* focused) {
            Frames(focused);
            for (const bool down : {true, false}) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, down);
                ImGui::GetIO().AddKeyEvent(ImGuiKey_Z, down);
                Frames(focused);
            }
        }

        const HotkeyMap _hotkeys;
        IntrusivePtr<RecordingTextWindow> _window;
        IntrusivePtr<SceneManager> _scenes;
        IntrusivePtr<ViewportWidget> _viewport;
        RecordingTextHandler _field;
    };

    TEST_F(ViewportTextInputTest, AFieldGetsTheKeysThatKeyboardNavigationWouldKeepInTheFocusedViewport) {
        Frames(kViewport);
        ASSERT_TRUE(ImGui::GetIO().WantCaptureKeyboard);

        CoreManager::GetUIInput().GetTextInput().Focus(_field);
        Frames(kViewport);
        EXPECT_FALSE(ImGui::GetIO().WantCaptureKeyboard);

        Frames(kOtherWindow);
        EXPECT_TRUE(ImGui::GetIO().WantCaptureKeyboard) << "the keys of another panel are not the field's";

        CoreManager::GetUIInput().GetTextInput().Blur();
        Frames(kViewport);
        EXPECT_TRUE(ImGui::GetIO().WantCaptureKeyboard);
    }

    TEST_F(ViewportTextInputTest, TheKeysOfAPlayingGameAreNotImGuisInTheFocusedViewport) {
        Frames(kViewport);
        ASSERT_TRUE(ImGui::GetIO().WantCaptureKeyboard);

        CoreManager::GetPlaySession().Play(true);
        Frames(kViewport);
        EXPECT_FALSE(ImGui::GetIO().WantCaptureKeyboard);
        const ImGuiWindow* const viewport = ImGui::FindWindowByName(kViewport);
        ASSERT_NE(viewport, nullptr);
        EXPECT_NE(viewport->Flags & ImGuiWindowFlags_NoNavInputs, 0);

        Frames(kOtherWindow);
        EXPECT_TRUE(ImGui::GetIO().WantCaptureKeyboard) << "another panel keeps the keyboard";

        CoreManager::GetPause().SetPaused(true);
        Frames(kViewport);
        EXPECT_TRUE(ImGui::GetIO().WantCaptureKeyboard) << "a paused game gets no keys";
    }

    TEST_F(ViewportTextInputTest, TheWindowSwitcherButtonOfAPadIsAPlayingGamesInTheFocusedViewport) {
        ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasGamepad;
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        // Whether ImGui took a press of the button for its window switcher
        const auto pressOpensTheSwitcher = [this] {
            Frames(kViewport);
            ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceLeft, true);
            Frames(kViewport);
            const bool opened = ImGui::GetCurrentContext()->NavWindowingTarget != nullptr;
            ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceLeft, false);
            Frames(kViewport);
            return opened;
        };
        ASSERT_TRUE(pressOpensTheSwitcher());

        CoreManager::GetPlaySession().Play(true);
        EXPECT_FALSE(pressOpensTheSwitcher());
    }

    TEST_F(ViewportTextInputTest, TheUndoChordIsNotTheEditorsWhileAFieldOfTheGameGetsTheKeys) {
        const CommandRecorder recorder;
        CoreManager::GetUIInput().GetTextInput().Focus(_field);

        PressUndo(kViewport);
        EXPECT_TRUE(recorder.commands.empty());

        PressUndo(kOtherWindow);
        EXPECT_EQ(recorder.commands, (Vector<PoolString>{EditorCommandIds::kEditUndo})) << "the keys of another panel are not the field's";
    }

    TEST_F(ViewportTextInputTest, TheInputMethodIsToldWhereTheFieldIsOnTheImage) {
        Frames(kViewport);
        CoreManager::GetUIInput().GetTextInput().Focus(_field);

        // The image fills the content of the window at one unit a pixel, whatever the density of the window
        const ImGuiWindow* const window = ImGui::FindWindowByName(kViewport);
        ASSERT_NE(window, nullptr);
        const ImVec2 image = window->ContentRegionRect.Min;
        const Rect area = Back(_window->starts).area;
        EXPECT_NEAR(area.x, image.x + _field.request.area.x, 1.0f);
        EXPECT_NEAR(area.y, image.y + _field.request.area.y, 1.0f);
        EXPECT_FLOAT_EQ(area.w, _field.request.area.w);
        EXPECT_FLOAT_EQ(area.h, _field.request.area.h);
    }

}  // namespace BECore::Tests
