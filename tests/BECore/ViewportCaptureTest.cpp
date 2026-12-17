// The viewport's picture as a file: where it goes, its name, its pixels, and the command that makes ViewportWidget ask the renderer for it (an ImGui context with no backend).

#include <BECore/Control/ControlService.h>
#include <BECore/DecodePng.h>
#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorHost.h>
#include <BECore/ScopedEditorVariable.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/SDLMainWindow.h>
#include <Events/SubscriptionHolder.h>
#include <Physics/PhysicsDebugDraw.h>
#include <SDL3/SDL_time.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Viewport/ViewportCapture.h>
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

        struct Toast {
            ToastLevel level;
            String text;
        };

        class ToastRecorder : public SubscriptionHolder {
        public:
            ToastRecorder() {
                Subscribe<EditorToastEvent, &ToastRecorder::OnToast>(this);
            }

            Vector<Toast> toasts;

        private:
            void OnToast(const EditorToastEvent& event) {
                toasts.push_back({event.level, event.text});
            }
        };

        class SizedTarget final : public IRenderTarget {
        public:
            SizedTarget(uint32_t width, uint32_t height) : _width(width), _height(height) {}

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
                return const_cast<SizedTarget*>(this);
            }

        private:
            uint32_t _width;
            uint32_t _height;
        };

        /// Keeps the last capture of a target it was asked for, unanswered
        class CapturingRenderer final : public RecordingRenderer {
        public:
            IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override {
                created = New<SizedTarget>(width, height);
                return created;
            }

            void RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback) override {
                ++requests;
                requested = std::move(target);
                answer = std::move(callback);
            }

            IntrusivePtr<IRenderTarget> created;
            IntrusivePtr<IRenderTarget> requested;
            CaptureCallback answer;
            int requests = 0;
        };

        /// Notes at each draw of its scene whether the physics debug draw was on
        class DebugDrawProbe final : public SceneSystem {
        public:
            explicit DebugDrawProbe(Scene&) {}

            void DrawOverlay(IRenderer&) override {
                on = PhysicsDebugDraw::GetInstance().GetOptions().enabled;
                passesWithout += on ? 0 : 1;
            }

            bool on = false;
            int passesWithout = 0;
        };

        PixelBuffer Image(uint32_t width, uint32_t height) {
            PixelBuffer image{width, height, {}};
            image.rgba.resize(static_cast<size_t>(width) * height * 4);
            for (size_t i = 0; i < image.rgba.size(); ++i) {
                image.rgba[i] = static_cast<uint8_t>(i * 7 % 251);
            }
            return image;
        }

        /// The files of @p folder by name, sorted; none for a folder that is missing
        Vector<String> FilesOf(const Path& folder) {
            Vector<String> names;
            if (GetFileInfo(folder)) {
                const auto walked = WalkDirectory(folder, WalkMode::Folder, [&](StringView name, FileKind) {
                    names.push_back(String(name));
                    return true;
                });
                EXPECT_TRUE(walked.has_value()) << (walked ? "" : walked.error().c_str());
            }
            std::sort(names.begin(), names.end());
            return names;
        }

    }  // namespace

    /// The person's folders are temporary ones for the whole case, so that a broken folder rule still writes nowhere real; BAGI_EDITOR_DIR names a temporary one too
    class ViewportCaptureTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _root = TestTempDirectory("ViewportCapture");
            MakeEmptyDirectory(_root);
            SetEditorPersonDirectory(_root / "person");
            SetViewportCapturePicturesDirectory(_root / "pictures");
            ResetLastViewportCapture();
            EngineEnvironment::EnsureCoreServices();
            _previousWindow = CoreManager::GetMainWindow();
            _variable.emplace();
            ScopedEditorVariable::Set((_root / "editor").CStr());
        }

        void TearDown() override {
            RemoveEditorRunDirectory();
            CoreManager::GetMainWindowManager().SetMainWindow(_previousWindow);
            _variable.reset();
            ResetLastViewportCapture();
            SetViewportCapturePicturesDirectory({});
            SetEditorPersonDirectory({});
            RemoveDirectory(_root);
        }

        /// A window with the flags of a start and no SDL window behind it: the flags are all the folder rule asks
        static void UseWindow(bool headless, bool hidden) {
            IntrusivePtr<SDLMainWindow> window = New<SDLMainWindow>();
            window->SetHeadless(headless);
            window->SetStartOptions(hidden, RenderBackendChoice::Auto);
            CoreManager::GetMainWindowManager().SetMainWindow(window);
        }

        [[nodiscard]] Path Captures() const {
            return _root / "editor" / "captures";
        }

        Path _root;
        ToastRecorder _recorder;

    private:
        IntrusivePtr<IMainWindow> _previousWindow;
        Optional<ScopedEditorVariable> _variable;
    };

    TEST_F(ViewportCaptureTest, ATakenNameGetsANumber) {
        SDL_DateTime time{};
        time.year = 2026;
        time.month = 3;
        time.day = 4;
        time.hour = 5;
        time.minute = 6;
        time.second = 7;

        for (const StringView name : {"viewport-20260304-050607.png", "viewport-20260304-050607-2.png", "viewport-20260304-050607-3.png"}) {
            const Path file = FreeViewportCapturePath(_root, time);
            EXPECT_EQ(file, _root / name);
            WriteFile(file, "taken");
        }
    }

    TEST_F(ViewportCaptureTest, OnlyAPersonsWindowWithoutTheVariableWritesIntoPictures) {
        UseWindow(false, false);
        EXPECT_EQ(ViewportCaptureDirectory(), Captures()) << "BAGI_EDITOR_DIR wins over a person's window";

        ScopedEditorVariable::Set(nullptr);
        EXPECT_EQ(ViewportCaptureDirectory(), _root / "pictures" / "Bagi Captures");

        for (const bool headless : {true, false}) {
            UseWindow(headless, !headless);
            const Path directory = ViewportCaptureDirectory();
            EXPECT_EQ(directory, EditorUserDirectory() / "captures");
            EXPECT_FALSE(directory.IsUnder(_root)) << "a run nobody sees has a folder of its own, neither of the person's";
        }

        CoreManager::GetMainWindowManager().SetMainWindow(IntrusivePtr<IMainWindow>());
        EXPECT_EQ(ViewportCaptureDirectory(), _root / "person" / "captures");
    }

    TEST_F(ViewportCaptureTest, TheFileIsTheImageWithoutItsAlpha) {
        const PixelBuffer image = Image(5, 3);

        SaveViewportCapture(image);

        const Vector<String> files = FilesOf(Captures());
        ASSERT_EQ(files.size(), 1u);
        const PixelBuffer written = DecodePng(ReadFileBytes(Captures() / files[0]));
        EXPECT_EQ(written.width, image.width);
        EXPECT_EQ(written.height, image.height);
        PixelBuffer expected = image;
        for (size_t alpha = 3; alpha < expected.rgba.size(); alpha += 4) {
            expected.rgba[alpha] = 255;
        }
        EXPECT_EQ(written.rgba, expected.rgba);

        ASSERT_EQ(_recorder.toasts.size(), 1u);
        EXPECT_EQ(_recorder.toasts[0].level, ToastLevel::Success);
        EXPECT_EQ(_recorder.toasts[0].text.find(files[0]), 0u) << "the toast is one cut line: " << _recorder.toasts[0].text.c_str();
    }

    TEST_F(ViewportCaptureTest, AFailedCaptureIsToldAndWritesNothing) {
        SaveViewportCapture(std::unexpected(String("the renderer is gone")));

        EXPECT_TRUE(FilesOf(Captures()).empty());
        ASSERT_EQ(_recorder.toasts.size(), 1u);
        EXPECT_EQ(_recorder.toasts[0].level, ToastLevel::Error);
        EXPECT_NE(_recorder.toasts[0].text.find("the renderer is gone"), String::npos);
    }

    TEST_F(ViewportCaptureTest, TheLastSavedFileIsKeptWithASerialThatMovesPerFile) {
        EXPECT_TRUE(GetLastViewportCapture().path.Empty());
        EXPECT_EQ(GetLastViewportCapture().serial, 0u);

        SaveViewportCapture(Image(2, 2));
        const Path first = GetLastViewportCapture().path;
        EXPECT_EQ(GetLastViewportCapture().serial, 1u);
        EXPECT_TRUE(first.IsUnder(Captures()));
        EXPECT_TRUE(IsFile(first));

        SaveViewportCapture(Image(2, 2));
        EXPECT_EQ(GetLastViewportCapture().serial, 2u);
        EXPECT_NE(GetLastViewportCapture().path, first) << "a second picture is a file of its own";
        EXPECT_TRUE(IsFile(GetLastViewportCapture().path));
    }

    TEST_F(ViewportCaptureTest, AFailedSaveLeavesTheLastCaptureAlone) {
        SaveViewportCapture(Image(2, 2));
        const ViewportCaptureRecord before = GetLastViewportCapture();

        SaveViewportCapture(std::unexpected(String("the renderer is gone")));

        EXPECT_EQ(GetLastViewportCapture().path, before.path);
        EXPECT_EQ(GetLastViewportCapture().serial, before.serial);
    }

    class ViewportCaptureWidgetTest : public ViewportCaptureTest {
    protected:
        void SetUp() override {
            ViewportCaptureTest::SetUp();
            _renderer = New<CapturingRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            UseWindow(true, false);
            _scenes = New<SceneManager>();
            EngineEnvironment::UseSceneManager(_scenes);

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;

            _viewport = New<ViewportWidget>();
            _viewport->SetControlService(_service);
            XmlDeserializer widgetConfig;
            ASSERT_TRUE(_viewport->Initialize(widgetConfig));
            Frames();
        }

        void TearDown() override {
            _viewport.Reset();
            ImGui::DestroyContext();
            EngineEnvironment::UseSceneManager({});
            _scenes.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            _renderer.Reset();
            ViewportCaptureTest::TearDown();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _viewport->Update();
            ImGui::Render();
        }

        void Frames() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        void Capture() {
            EditorCommandEvent::Emit(EditorCommandIds::kViewportCapture);
            Frames();
        }

        /// The request was dropped for good: nothing is asked of the renderer, now or when the viewport draws again
        void ExpectRefused() {
            EXPECT_EQ(_renderer->requests, 0);
            ASSERT_EQ(_recorder.toasts.size(), 1u);
            EXPECT_EQ(_recorder.toasts[0].level, ToastLevel::Warning);
        }

        /// `viewport_screenshot` as a client posts it; the answer is empty until the frame the call waits for has ended
        void Post(StringView params = {}) {
            _reply = ControlReply();
            _service.Post(MakeRequestText(1, "viewport_screenshot", params), [this](const String& text) { _reply = ControlReply(StringView(text)); });
            _service.Drain();
        }

        /// A frame as `Application::RunFrame` makes it: the commands of the control API, the widgets' update, the present (the renderer answers) and the end of the frame
        void RunFrame() {
            _service.Drain();
            Frame();
            if (_renderer->answer) {
                _renderer->answer(Image(8, 6));
                _renderer->answer = {};
            }
            _service.EndFrame();
        }

        ControlService _service;
        ControlReply _reply;
        IntrusivePtr<CapturingRenderer> _renderer;
        IntrusivePtr<SceneManager> _scenes;
        IntrusivePtr<ViewportWidget> _viewport;
    };

    TEST_F(ViewportCaptureWidgetTest, TheCommandCapturesTheViewportsTargetOnce) {
        Capture();

        ASSERT_EQ(_renderer->requests, 1);
        EXPECT_EQ(_renderer->requested, _renderer->created);
        const ImGuiWindow* const window = ImGui::FindWindowByName(kViewport);
        ASSERT_NE(window, nullptr);
        EXPECT_EQ(_renderer->requested->GetWidth(), static_cast<uint32_t>(window->ContentRegionRect.GetWidth()));
        EXPECT_EQ(_renderer->requested->GetHeight(), static_cast<uint32_t>(window->ContentRegionRect.GetHeight()));

        _renderer->answer(Image(4, 4));
        EXPECT_EQ(FilesOf(Captures()).size(), 1u);
    }

    TEST_F(ViewportCaptureWidgetTest, OnlyTheCapturedPassGoesWithoutThePhysicsDebugDraw) {
        XmlDeserializer scene;
        ASSERT_TRUE(scene.LoadFromString(SceneConfigText("")));
        _scenes->Deserialize(scene);
        _scenes->Initialize();
        DebugDrawProbe& probe = Require(_scenes->GetActiveScene()).GetOrMakeSystem<DebugDrawProbe>();
        bool& enabled = PhysicsDebugDraw::GetInstance().GetOptions().enabled;
        const bool before = std::exchange(enabled, true);

        Capture();

        EXPECT_EQ(_renderer->requests, 1);
        EXPECT_EQ(probe.passesWithout, 1);
        EXPECT_TRUE(probe.on) << "the frames after the capture draw it again";
        EXPECT_TRUE(enabled);
        enabled = before;
    }

    TEST_F(ViewportCaptureWidgetTest, ACallPostedBetweenFramesIsAnsweredByTheNextFramesPass) {
        Post();
        ASSERT_FALSE(_reply.IsOk());

        RunFrame();

        ASSERT_TRUE(_reply.IsOk()) << _reply.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(_reply.Result(), "width"), 8);
        EXPECT_EQ(_renderer->requests, 1);
        EXPECT_TRUE(_recorder.toasts.empty()) << "a call is answered, not toasted";
        EXPECT_TRUE(FilesOf(Captures()).empty());
    }

    TEST_F(ViewportCaptureWidgetTest, ACallToAClosedOrCollapsedViewportSaysWhyAndAsksForNothing) {
        _viewport->SetOpen(false);
        Post();
        RunFrame();
        EXPECT_EQ(_reply.ErrorCode(), "viewport_not_shown");
        EXPECT_NE(_reply.ErrorMessage().find("closed"), String::npos);
        _viewport->SetOpen(true);

        ImGui::SetWindowCollapsed(kViewport, true);
        Frames();
        Post();
        RunFrame();
        EXPECT_EQ(_reply.ErrorCode(), "viewport_not_shown");
        ImGui::SetWindowCollapsed(kViewport, false);
        Frames();

        EXPECT_EQ(_renderer->requests, 0);
        EXPECT_TRUE(_recorder.toasts.empty());
    }

    TEST_F(ViewportCaptureWidgetTest, TheHotkeysCaptureThatWaitsMakesACallBusyAndTheCallsMakesAnotherHotkeyWarn) {
        EditorCommandEvent::Emit(EditorCommandIds::kViewportCapture);
        Post();
        EXPECT_EQ(_reply.ErrorCode(), "capture_busy");
        Frames();
        EXPECT_EQ(_renderer->requests, 1);

        Post();
        ASSERT_FALSE(_reply.IsOk());
        EditorCommandEvent::Emit(EditorCommandIds::kViewportCapture);
        ASSERT_EQ(_recorder.toasts.size(), 1u);
        EXPECT_EQ(_recorder.toasts[0].level, ToastLevel::Warning);
        RunFrame();
        EXPECT_TRUE(_reply.IsOk()) << _reply.ErrorMessage().c_str();
    }

    TEST_F(ViewportCaptureWidgetTest, TheMethodIsTheWidgetsForItsLifetime) {
        _viewport.Reset();

        Post();

        EXPECT_EQ(_reply.ErrorCode(), "unknown_method");
    }

    TEST_F(ViewportCaptureWidgetTest, AClosedViewportCapturesNothing) {
        _viewport->SetOpen(false);
        Capture();
        _viewport->SetOpen(true);
        Frames();

        ExpectRefused();
    }

    TEST_F(ViewportCaptureWidgetTest, ACollapsedViewportCapturesNothing) {
        ImGui::SetWindowCollapsed(kViewport, true);
        Frames();
        Capture();
        ImGui::SetWindowCollapsed(kViewport, false);
        Frames();

        ExpectRefused();
    }

    TEST_F(ViewportCaptureWidgetTest, TheBrowserEditorCapturesNothingByTheChordEither) {
        const ScopedEditorHost host(EditorHostKind::Browser);

        Capture();

        EXPECT_FALSE(IsEditorCommandAvailable("viewport.capture"));
        EXPECT_EQ(_renderer->requests, 0);
        EXPECT_TRUE(_recorder.toasts.empty());
    }

}  // namespace BECore::Tests
