// What the Viewport does with no picture to show (a render target that cannot be made, input held while it is away) and with a cursor the game asks to capture.
// An ImGui context with no backend.

#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputMap.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/PlayPause.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingRenderer.h>
#include <Common/RecordingTextWindow.h>
#include <Common/SceneTestSupport.h>
#include <CoreSDL/SDLEventsProvider.h>
#include <Events/SDLEvents.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/Viewport/ViewportToolbarState.h>
#include <Widgets/Viewport/ViewportWidget.h>
#include <cmath>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr const char* kViewport = "Viewport";
        constexpr uint32_t kTargetWidth = 320;
        constexpr uint32_t kTargetHeight = 240;

        class SwitchableRenderer final : public RecordingRenderer {
        public:
            IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override {
                ++requests;
                return failing ? IntrusivePtr<IRenderTarget>() : RecordingRenderer::CreateRenderTarget(width, height);
            }

            bool failing = false;
            int requests = 0;
        };

        class EditModeToolbar final : public DefaultViewportToolbar {
        public:
            [[nodiscard]] ViewportInputMode GetInputMode() const override {
                return ViewportInputMode::Edit;
            }
        };

        /// Whether the window of the viewport drew the warning colour at the left edge of its image, halfway down, where only a frame of the image reaches
        bool HasPlayFrame() {
            const ImGuiWindow* const window = ImGui::FindWindowByName(kViewport);
            if (window == nullptr) {
                ADD_FAILURE() << "no viewport window";
                return false;
            }
            constexpr float kEdgeReach = 4.0f;
            const ImU32 warning = ImGui::ColorConvertFloat4ToU32(GetImGuiPalette().warning);
            const ImRect& content = window->ContentRegionRect;
            for (const ImDrawVert& vertex : window->DrawList->VtxBuffer) {
                if (vertex.col == warning && std::abs(vertex.pos.x - content.Min.x) <= kEdgeReach && vertex.pos.y > content.Min.y) {
                    return true;
                }
            }
            return false;
        }

        /// Whether the window of the viewport drew text in the top right of its image, where only the mark of the click target writes
        bool HasClicksMark() {
            const ImGuiWindow* const window = ImGui::FindWindowByName(kViewport);
            if (window == nullptr) {
                ADD_FAILURE() << "no viewport window";
                return false;
            }
            constexpr float kRows = 3.0f;  // the depth of the corner that is looked at, in text lines
            const ImU32 text = ImGui::ColorConvertFloat4ToU32(GetImGuiPalette().text);
            const ImRect& content = window->ContentRegionRect;
            for (const ImDrawVert& vertex : window->DrawList->VtxBuffer) {
                if (vertex.col == text && vertex.pos.x > content.GetCenter().x && vertex.pos.y > content.Min.y && vertex.pos.y < content.Min.y + kRows * ImGui::GetFontSize()) {
                    return true;
                }
            }
            return false;
        }

        /// A toolbar that chooses the input mode and the size of the target, which is what a resize is
        class CustomSizeToolbar final : public DefaultViewportToolbar {
        public:
            [[nodiscard]] PreviewSettings GetPreview() const override {
                PreviewSettings preview;
                preview.shape.custom = true;
                preview.shape.customWidth = width;
                preview.shape.customHeight = kTargetHeight;
                return preview;
            }

            [[nodiscard]] ViewportInputMode GetInputMode() const override {
                return mode;
            }

            uint32_t width = kTargetWidth;
            ViewportInputMode mode = ViewportInputMode::Play;
        };

        /// What reached the game
        class GameMouse : public SubscriptionHolder {
        public:
            GameMouse() {
                Subscribe<SDLEvents::MouseButtonDownEvent, &GameMouse::OnDown>(this);
                Subscribe<SDLEvents::MouseButtonUpEvent, &GameMouse::OnUp>(this);
                Subscribe<SDLEvents::MouseMotionEvent, &GameMouse::OnMotion>(this);
            }

            int downs = 0;
            int ups = 0;
            int motions = 0;

        private:
            void OnDown(const SDLEvents::MouseButtonDownEvent&) {
                ++downs;
            }
            void OnUp(const SDLEvents::MouseButtonUpEvent&) {
                ++ups;
            }
            void OnMotion(const SDLEvents::MouseMotionEvent&) {
                ++motions;
            }
        };

    }  // namespace

    class ViewportWidgetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<SwitchableRenderer>();
            _renderer->makesRenderTargets = true;
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            _scenes = New<SceneManager>();
            EngineEnvironment::UseSceneManager(_scenes);

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;

            _viewport = New<ViewportWidget>();
            XmlDeserializer widgetConfig;
            ASSERT_TRUE(_viewport->Initialize(widgetConfig));
        }

        void TearDown() override {
            _viewport.Reset();
            ImGui::DestroyContext();
            CoreManager::GetPause().SetPaused(false);
            CoreManager::GetInputMap().ReleaseAll();
            CoreManager::GetInputMap().Reload();
            CoreManager::GetPlaySession().Reset();
            EngineEnvironment::UseSceneManager({});
            _scenes.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            _viewport->Update();
            ImGui::Render();
        }

        void MouseAt(ImVec2 position) {
            ImGui::GetIO().AddMousePosEvent(position.x, position.y);
            Frame();
        }

        /// Puts the pointer on the middle of the image
        void HoverImage() {
            Frame();
            const ImGuiWindow* const window = ImGui::FindWindowByName(kViewport);
            ASSERT_NE(window, nullptr);
            _onImage = window->ContentRegionRect.GetCenter();
            MouseAt(_onImage);
            MouseAt(_onImage);  // hovered: the first frame at a place only finds the window under the pointer
        }

        /// Holds the left button down on the image, in the game
        void PressOnImage() {
            HoverImage();
            LeftButton(true);
        }

        /// @return whether the cursor is captured after a click on the image
        bool CapturedByAClick() {
            PressOnImage();
            LeftButton(false);
            return CoreManager::GetCursorCapture().IsInEffect();
        }

        static bool IsImGuiMouseTaken() {
            return (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouse) != 0;
        }

        static void EmitEvent(SDL_EventType type, SDL_Keycode key = SDLK_UNKNOWN) {
            SDL_Event event{};
            event.type = type;
            if (type == SDL_EVENT_KEY_DOWN) {
                event.key.key = key;
            }
            SDLEvents::SDLEventWrapper::Emit(event);
        }

        void LeftButton(bool down) {
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
            Frame();
        }

        /// The action held by the left button
        static PoolString BindLeftButton() {
            InputActions bindings;
            InputActionRow& row = bindings._actions.emplace_back();
            row._action = "ViewportTestFire"_intern;
            row._mouse = "left";
            CoreManager::GetInputMap().SetBindings(bindings);
            return row._action;
        }

        IntrusivePtr<SwitchableRenderer> _renderer;
        IntrusivePtr<SceneManager> _scenes;
        IntrusivePtr<ViewportWidget> _viewport;
        ImVec2 _onImage{0.0f, 0.0f};
    };

    /// The window's events through the provider to an editor with a Viewport. ImGui's own queue is fed apart, as its backend does
    class ViewportProviderTest : public ViewportWidgetTest {
    protected:
        void SetUp() override {
            ASSERT_TRUE(SDL_Init(SDL_INIT_EVENTS));
            SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
            ASSERT_TRUE(_provider.Initialize());
            CoreManager::GetMainWindowManager().SetMainWindow(New<RecordingTextWindow>());
            ViewportWidgetTest::SetUp();
        }

        void TearDown() override {
            _provider.Destroy();
            ViewportWidgetTest::TearDown();
            CoreManager::GetMainWindowManager().SetMainWindow(IntrusivePtr<IMainWindow>());
            SDL_Quit();
        }

        void WindowButton(bool down) {
            SDL_Event event{};
            event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            event.button.which = 1;
            event.button.button = SDL_BUTTON_LEFT;
            event.button.down = down;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
            _provider.ProcessEvents();
        }

        void WindowFinger(SDL_EventType type) {
            SDL_Event event{};
            event.type = type;
            event.tfinger.touchID = 1;
            event.tfinger.fingerID = 1;
            event.tfinger.x = 0.5f;
            event.tfinger.y = 0.5f;
            event.tfinger.windowID = 1;
            ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
            _provider.ProcessEvents();
        }

        SDLEventsProvider _provider;
    };

    TEST_F(ViewportWidgetTest, ATargetThatCannotBeMadeIsAskedForAgainUntilItIsAndLoggedOncePerSize) {
        CustomSizeToolbar toolbar;
        const ViewportToolbarHandle handle = ViewportToolbarRegistry::GetInstance().Register(toolbar);
        const LogRecorder log;
        const auto errors = [&log] {
            LogEvent::Flush();
            return log.Count(LogLevel::Error, {"no render target"});
        };
        _renderer->failing = true;
        Frame();
        Frame();
        Frame();
        EXPECT_EQ(_renderer->requests, 3);
        EXPECT_EQ(errors(), 1u);

        toolbar.width = 2 * kTargetWidth;
        Frame();
        Frame();
        EXPECT_EQ(_renderer->requests, 5);
        EXPECT_EQ(errors(), 2u);

        _renderer->failing = false;
        Frame();
        Frame();
        EXPECT_EQ(_renderer->requests, 6);
        EXPECT_EQ(errors(), 2u);
    }

    TEST_F(ViewportWidgetTest, AGamePressHeldWhileThePanelIsClosedIsForgotten) {
        const GameMouse game;
        const ImVec2 offImage{kDisplaySize.x - 1.0f, kDisplaySize.y - 1.0f};
        ASSERT_NO_FATAL_FAILURE(PressOnImage());
        ASSERT_EQ(game.downs, 1);

        _viewport->SetOpen(false);
        Frame();
        LeftButton(false);
        _viewport->SetOpen(true);
        Frame();

        const int motionsBefore = game.motions;
        MouseAt(offImage);
        MouseAt({offImage.x - 1.0f, offImage.y});
        EXPECT_EQ(game.motions, motionsBefore);
    }

    TEST_F(ViewportWidgetTest, AGamePressHeldWhenTheGameIsPausedDoesNotStayDown) {
        const GameMouse game;
        const PoolString fire = BindLeftButton();
        ASSERT_NO_FATAL_FAILURE(PressOnImage());
        ASSERT_TRUE(CoreManager::GetInputMap().IsDown(fire));

        CoreManager::GetPause().SetPaused(true);
        Frame();
        LeftButton(false);
        CoreManager::GetPause().SetPaused(false);
        Frame();

        EXPECT_FALSE(CoreManager::GetInputMap().IsDown(fire));
        EXPECT_EQ(game.ups, 1);
    }

    TEST_F(ViewportWidgetTest, AGamePressOutlivesScenesReplacedWithNoStop) {
        const GameMouse game;
        const PoolString fire = BindLeftButton();
        ASSERT_NO_FATAL_FAILURE(PressOnImage());

        ScenesWillRestoreEvent::Emit();
        Frame();
        ASSERT_TRUE(CoreManager::GetInputMap().IsDown(fire));
        LeftButton(false);

        EXPECT_FALSE(CoreManager::GetInputMap().IsDown(fire));
        EXPECT_EQ(game.ups, 1);
    }

    TEST_F(ViewportWidgetTest, AClickOnTheImageCapturesTheAskedCursorAndNeitherTheGameNorImGuiHearsTheMouse) {
        const GameMouse game;
        const PoolString fire = BindLeftButton();
        CursorCapture& cursor = CoreManager::GetCursorCapture();
        cursor.Request(true);
        ASSERT_NO_FATAL_FAILURE(HoverImage());
        ASSERT_FALSE(cursor.IsInEffect());
        const int motions = game.motions;

        LeftButton(true);
        EXPECT_TRUE(cursor.IsInEffect());
        EXPECT_TRUE(IsImGuiMouseTaken());
        LeftButton(false);

        MouseAt({kDisplaySize.x - 1.0f, kDisplaySize.y - 1.0f});
        LeftButton(true);
        LeftButton(false);
        Frame();

        EXPECT_EQ(game.downs, 0);
        EXPECT_EQ(game.ups, 0);
        EXPECT_EQ(game.motions, motions);
        EXPECT_FALSE(CoreManager::GetInputMap().IsDown(fire));
        // A click ImGui sees over no window would leave the game without the keys
        EXPECT_EQ(ImGui::GetCurrentContext()->NavWindow, ImGui::FindWindowByName(kViewport));

        cursor.Request(false);
        Frame();
        EXPECT_FALSE(IsImGuiMouseTaken());
    }

    TEST_F(ViewportWidgetTest, EscapeAPauseALostFocusTheEditModeAndAClosedPanelTakeTheCursorBackUntilTheNextClick) {
        CustomSizeToolbar toolbar;
        const ViewportToolbarHandle handle = ViewportToolbarRegistry::GetInstance().Register(toolbar);
        CursorCapture& cursor = CoreManager::GetCursorCapture();
        cursor.Request(true);

        ASSERT_TRUE(CapturedByAClick());
        EmitEvent(SDL_EVENT_KEY_DOWN, SDLK_ESCAPE);
        EXPECT_FALSE(cursor.IsGranted());
        EXPECT_FALSE(IsImGuiMouseTaken());

        // The Escape of `imgui_key`, which ImGui alone hears
        ASSERT_TRUE(CapturedByAClick());
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
        Frame();
        EXPECT_FALSE(cursor.IsGranted());
        EXPECT_FALSE(IsImGuiMouseTaken());
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
        Frame();

        ASSERT_TRUE(CapturedByAClick());
        CoreManager::GetPause().SetPaused(true);
        Frame();
        CoreManager::GetPause().SetPaused(false);
        Frame();
        EXPECT_FALSE(cursor.IsInEffect());
        EXPECT_FALSE(IsImGuiMouseTaken());

        ASSERT_TRUE(CapturedByAClick());
        EmitEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
        EXPECT_FALSE(cursor.IsGranted());

        ASSERT_TRUE(CapturedByAClick());
        toolbar.mode = ViewportInputMode::Edit;
        Frame();
        EXPECT_FALSE(cursor.IsGranted());
        EXPECT_FALSE(IsImGuiMouseTaken());
        EXPECT_FALSE(CapturedByAClick());
        toolbar.mode = ViewportInputMode::Play;

        ASSERT_TRUE(CapturedByAClick());
        _viewport->SetOpen(false);
        Frame();
        EXPECT_FALSE(cursor.IsGranted());
        EXPECT_FALSE(IsImGuiMouseTaken());
    }

    TEST_F(ViewportWidgetTest, AViewportThatDiesLeavesTheCursorGrantedAndImGuiItsMouse) {
        CursorCapture& cursor = CoreManager::GetCursorCapture();
        EXPECT_FALSE(cursor.IsGranted());
        cursor.Request(true);
        ASSERT_TRUE(CapturedByAClick());

        _viewport.Reset();

        EXPECT_TRUE(cursor.IsGranted());
        EXPECT_FALSE(IsImGuiMouseTaken());
    }

    TEST_F(ViewportWidgetTest, TheMouseOverTheImageMovesTheMouseAxesInWindowUnitsWhateverTheZoom) {
        constexpr float kMove = 10.0f;
        CustomSizeToolbar toolbar;
        toolbar.width = 8 * kTargetWidth;  // wider than the panel, so the image is shown smaller
        const ViewportToolbarHandle handle = ViewportToolbarRegistry::GetInstance().Register(toolbar);
        InputActions bindings;
        InputAxisRow& row = bindings._axes.emplace_back();
        row._axis = "ViewportTestLook"_intern;
        row._mouse = "x";
        InputMap& input = CoreManager::GetInputMap();
        input.SetBindings(bindings);
        ASSERT_NO_FATAL_FAILURE(HoverImage());
        input.ReleaseAll();

        MouseAt({_onImage.x + kMove, _onImage.y});
        input.LatchMouseMovement();

        EXPECT_FLOAT_EQ(input.GetAxis("ViewportTestLook"_intern), kMove);
    }

    TEST_F(ViewportProviderTest, TheReleaseOfTheCapturingClickDoesNotReachTheGame) {
        const GameMouse game;
        CursorCapture& cursor = CoreManager::GetCursorCapture();
        cursor.Request(true);
        ASSERT_NO_FATAL_FAILURE(HoverImage());

        ASSERT_NO_FATAL_FAILURE(WindowButton(true));
        LeftButton(true);
        ASSERT_TRUE(cursor.IsInEffect());
        ASSERT_NO_FATAL_FAILURE(WindowButton(false));
        LeftButton(false);
        EXPECT_EQ(game.downs, 0);
        EXPECT_EQ(game.ups, 0);

        // The next click is the game's, whole
        ASSERT_NO_FATAL_FAILURE(WindowButton(true));
        ASSERT_NO_FATAL_FAILURE(WindowButton(false));
        EXPECT_EQ(game.downs, 1);
        EXPECT_EQ(game.ups, 1);
    }

    TEST_F(ViewportProviderTest, AFingerDuringACaptureAndAClickRightAfterItDoNotReachTheGame) {
        const GameMouse game;
        CursorCapture& cursor = CoreManager::GetCursorCapture();
        cursor.Request(true);
        ASSERT_TRUE(CapturedByAClick());

        ASSERT_NO_FATAL_FAILURE(WindowFinger(SDL_EVENT_FINGER_DOWN));
        ASSERT_NO_FATAL_FAILURE(WindowFinger(SDL_EVENT_FINGER_UP));
        EXPECT_EQ(game.downs, 0) << "a finger";

        // Before the frame that gives ImGui its mouse back
        EmitEvent(SDL_EVENT_KEY_DOWN, SDLK_ESCAPE);
        ASSERT_FALSE(cursor.IsInEffect());
        ASSERT_NO_FATAL_FAILURE(WindowButton(true));
        ASSERT_NO_FATAL_FAILURE(WindowButton(false));
        EXPECT_EQ(game.downs, 0) << "a click after Escape";
    }

    TEST_F(ViewportProviderTest, APressOfACaptureReleasedInThePassThatEndsItGivesTheGameOneUp) {
        const GameMouse game;
        const PoolString fire = BindLeftButton();
        CoreManager::GetCursorCapture().Request(true);
        ASSERT_TRUE(CapturedByAClick());
        ASSERT_NO_FATAL_FAILURE(WindowButton(true));
        ASSERT_EQ(game.downs, 1);

        EmitEvent(SDL_EVENT_KEY_DOWN, SDLK_ESCAPE);
        ASSERT_NO_FATAL_FAILURE(WindowButton(false));

        EXPECT_EQ(game.ups, 1);
        EXPECT_FALSE(CoreManager::GetInputMap().IsDown(fire));
    }

    TEST_F(ViewportProviderTest, APressOfACaptureReleasedAfterImGuiHasItsMouseBackGivesTheGameOneUp) {
        const GameMouse game;
        CoreManager::GetCursorCapture().Request(true);
        ASSERT_TRUE(CapturedByAClick());
        ASSERT_NO_FATAL_FAILURE(WindowButton(true));

        EmitEvent(SDL_EVENT_KEY_DOWN, SDLK_ESCAPE);
        Frame();
        Frame();
        ASSERT_TRUE(ImGui::GetIO().WantCaptureMouse);
        ASSERT_NO_FATAL_FAILURE(WindowButton(false));

        EXPECT_EQ(game.ups, 1);
    }

    TEST_F(ViewportProviderTest, APressOfACaptureIsReleasedByThePassThatEndsItAndItsOwnReleaseIsNotHeard) {
        const GameMouse game;
        const PoolString fire = BindLeftButton();
        CoreManager::GetCursorCapture().Request(true);
        ASSERT_TRUE(CapturedByAClick());
        ASSERT_NO_FATAL_FAILURE(WindowButton(true));

        EmitEvent(SDL_EVENT_KEY_DOWN, SDLK_ESCAPE);
        _provider.ProcessEvents();
        EXPECT_EQ(game.ups, 1);
        EXPECT_FALSE(CoreManager::GetInputMap().IsDown(fire));

        // No ImGui, as in a Play build: nothing but the provider keeps the release from the game
        ImGui::GetIO().WantCaptureMouse = false;
        ASSERT_NO_FATAL_FAILURE(WindowButton(false));
        EXPECT_EQ(game.ups, 1);
    }

    TEST_F(ViewportWidgetTest, TheClicksMarkIsDrawnOnlyWhileTheAppPlays) {
        PlaySession& play = CoreManager::GetPlaySession();
        play.BeginEditing();
        Frame();
        Frame();
        EXPECT_FALSE(HasClicksMark());

        play.Play(true);
        Frame();
        EXPECT_TRUE(HasClicksMark());

        play.Stop();
        Frame();
        EXPECT_FALSE(HasClicksMark());
    }

    TEST_F(ViewportWidgetTest, TheImageHasAWarningFrameForTheWholePlayInEitherInputModeAndNoneWhileEditing) {
        PlaySession& play = CoreManager::GetPlaySession();
        play.BeginEditing();
        Frame();
        Frame();
        EXPECT_FALSE(HasPlayFrame());

        play.Play(true);
        Frame();
        EXPECT_TRUE(HasPlayFrame());

        CoreManager::GetPause().SetPaused(true);
        EditModeToolbar toolbar;
        const ViewportToolbarHandle handle = ViewportToolbarRegistry::GetInstance().Register(toolbar);
        Frame();
        EXPECT_TRUE(HasPlayFrame());

        play.Stop();
        Frame();
        EXPECT_FALSE(HasPlayFrame());
    }

    TEST_F(ViewportWidgetTest, ThePassOfTheViewportLeavesTheCameraOutWhileTheScenesAreEdited) {
        _scenes = LoadTestScenes(R"(<SceneManager><scenes>
  <scene type="Scene" name="Camera" viewWidth="400" viewHeight="200"><nodes>
    <node name="Camera"><components>
      <component type="TransformComponent" x="300" y="150"/>
      <component type="Camera2DComponent" zoom="2"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)");
        EngineEnvironment::UseSceneManager(_scenes);
        _scenes->Initialize();
        _scenes->SetActiveScene("Camera"_intern);
        Scene* const scene = _scenes->GetSceneByName("Camera"_intern);
        ASSERT_NE(scene, nullptr);
        const ViewTransform camera = ViewTransform::Camera(300.0f, 150.0f, 2.0f, 400.0f, 200.0f);
        const auto fitOfThePass = [&] {
            const Vec2 output = scene->GetDrawOutputSize();
            return ViewTransform::Fit(400.0f, 200.0f, output.x, output.y);
        };

        CoreManager::GetPlaySession().BeginEditing();
        Frame();
        Frame();
        EXPECT_EQ(scene->GetViewTransform(), fitOfThePass());

        // The override lives for the pass alone
        _scenes->DrawAll();
        EXPECT_EQ(scene->GetCameraTransform(), camera);

        CoreManager::GetPlaySession().Reset();
        Frame();
        EXPECT_EQ(scene->GetViewTransform(), fitOfThePass().Compose(camera));
    }

}  // namespace BECore::Tests
