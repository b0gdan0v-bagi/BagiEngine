// The viewport under a finger, in an ImGui context with no backend: ImGui's own queue carries the first finger (the synthesized touch mouse, stepped through the
// touch adapter as ImGuiWidget does) and SDL finger events, emitted as the application does, carry the second one.

#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Events/SDLEvents.h>
#include <SDL3/SDL_events.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/ImGuiTouchInput.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <Widgets/Viewport/ViewportToolbarState.h>
#include <Widgets/Viewport/ViewportWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr const char* kViewport = "Viewport";
        constexpr int kMaxDrainFrames = 30;
        constexpr float kStepUnits = 6.0f;
        constexpr SDL_TouchID kScreen = 5;
        constexpr SDL_WindowID kWindow = 1;
        constexpr SDL_FingerID kFirst = 21;
        constexpr SDL_FingerID kSecond = 22;
        constexpr float kPercentTolerance = 0.5f;

        /// A square node whose middle is a known distance from the image's corner: the node gizmo's move handle sits there
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Box"><components>
      <component type="TransformComponent" x="300" y="300"/>
      <component type="RectComponent" width="200" height="200"/>
      <component type="QuadRendererComponent"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// What the toolbar of the viewport is told, and the input mode it holds
        class FakeToolbar final : public DefaultViewportToolbar {
        public:
            [[nodiscard]] ViewportInputMode GetInputMode() const override {
                return mode;
            }

            void PublishCamera(float zoomPercent, bool isMoved) override {
                percent = zoomPercent;
                moved = isMoved;
            }

            ViewportInputMode mode = ViewportInputMode::Edit;
            float percent = 0.0f;
            bool moved = false;
        };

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

        /// What the viewport sent to the editor and to the game
        class Receiver : public SubscriptionHolder {
        public:
            Receiver() {
                Subscribe<ViewportEditClickEvent, &Receiver::OnClick>(this);
                Subscribe<ViewportBoxSelectEvent, &Receiver::OnBox>(this);
                Subscribe<NodeTransformEditEvent, &Receiver::OnTransform>(this);
                Subscribe<SDLEvents::MouseButtonDownEvent, &Receiver::OnDown>(this);
                Subscribe<SDLEvents::MouseMotionEvent, &Receiver::OnMotion>(this);
            }

            Vector<ViewportEditClickEvent> clicks;
            int boxes = 0;
            int transforms = 0;
            int gameDowns = 0;
            int gameMotions = 0;

        private:
            void OnClick(const ViewportEditClickEvent& click) {
                clicks.push_back(click);
            }
            void OnBox(const ViewportBoxSelectEvent&) {
                ++boxes;
            }
            void OnTransform(const NodeTransformEditEvent&) {
                ++transforms;
            }
            void OnDown(const SDLEvents::MouseButtonDownEvent&) {
                ++gameDowns;
            }
            void OnMotion(const SDLEvents::MouseMotionEvent&) {
                ++gameMotions;
            }
        };

        /// Counts the draws of the viewport's toolbar
        class BarProbe final : public IPanelBar {
        public:
            void DrawBar() override {
                ++draws;
            }

            int draws = 0;
        };

        SDL_Event FingerEvent(SDL_EventType type, SDL_FingerID id, ImVec2 at) {
            SDL_Event event{};
            event.tfinger.type = type;
            event.tfinger.touchID = kScreen;
            event.tfinger.fingerID = id;
            event.tfinger.windowID = kWindow;
            event.tfinger.x = at.x / kDisplaySize.x;
            event.tfinger.y = at.y / kDisplaySize.y;
            return event;
        }

    }  // namespace

    class ViewportTouchWidgetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<TargetRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            XmlDeserializer scenes;
            ASSERT_TRUE(scenes.LoadFromString(kScenesXml));
            _scenes = New<SceneManager>();
            _scenes->Deserialize(scenes);
            ASSERT_FALSE(scenes.HasErrors());
            _scenes->Initialize();
            _scenes->SetActiveScene("Main"_intern);
            EngineEnvironment::UseSceneManager(_scenes);
            CoreManager::GetPlaySession().BeginEditing();

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            io.Fonts->AddFontDefault();

            _toolbarHandle = ViewportToolbarRegistry::GetInstance().Register(_toolbar);
            _viewport = New<ViewportWidget>();
            XmlDeserializer widgetConfig;
            ASSERT_TRUE(_viewport->Initialize(widgetConfig));
            Frames(3);
            const ImGuiWindow* const window = ImGui::FindWindowByName(kViewport);
            ASSERT_NE(window, nullptr);
            _imageMin = window->ContentRegionRect.Min;
            _imageCenter = window->ContentRegionRect.GetCenter();
        }

        void TearDown() override {
            _viewport.Reset();
            _toolbarHandle.Reset();
            ImGui::DestroyContext();
            CoreManager::GetPlaySession().Reset();
            EngineEnvironment::UseSceneManager({});
            _scenes.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        void Frame() {
            ImGuiIO& io = ImGui::GetIO();
            io.DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _touch.Update(io);
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            _viewport->Update();
            ImGui::Render();
        }

        void Frames(int count) {
            for (int i = 0; i < count; ++i) {
                Frame();
            }
        }

        /// Frames until ImGui has taken the whole queue
        void Drain() {
            for (int frames = 0; ImGui::GetCurrentContext()->InputEventsQueue.Size != 0 && frames < kMaxDrainFrames; ++frames) {
                Frame();
            }
            ASSERT_EQ(ImGui::GetCurrentContext()->InputEventsQueue.Size, 0);
        }

        void FingerDown(ImVec2 at) {
            ImGuiIO& io = ImGui::GetIO();
            Emit(FingerEvent(SDL_EVENT_FINGER_DOWN, kFirst, at));
            io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
            io.AddMousePosEvent(at.x, at.y);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            Drain();
            _finger = at;
        }

        void FingerMoveTo(ImVec2 to) {
            ImGuiIO& io = ImGui::GetIO();
            const float dx = to.x - _finger.x;
            const float dy = to.y - _finger.y;
            const int steps = std::max(1, static_cast<int>(std::ceil(std::sqrt(dx * dx + dy * dy) / kStepUnits)));
            for (int i = 1; i <= steps; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(steps);
                const ImVec2 at{_finger.x + dx * t, _finger.y + dy * t};
                Emit(FingerEvent(SDL_EVENT_FINGER_MOTION, kFirst, at));
                io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
                io.AddMousePosEvent(at.x, at.y);
                Drain();
            }
            _finger = to;
        }

        void FingerUp() {
            ImGuiIO& io = ImGui::GetIO();
            Emit(FingerEvent(SDL_EVENT_FINGER_UP, kFirst, _finger));
            io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            Drain();
            Frames(2);
        }

        /// A drag of the left button of a mouse from @p from to @p to
        void MouseDrag(ImVec2 from, ImVec2 to) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
            io.AddMousePosEvent(from.x, from.y);
            Drain();
            Frames(2);
            io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            Drain();
            io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
            io.AddMousePosEvent(to.x, to.y);
            Drain();
            Frames(2);
            io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            Drain();
            Frames(2);
        }

        static void Emit(const SDL_Event& event) {
            SDLEvents::SDLEventWrapper::Emit(event);
        }

        void SelectBox() {
            SceneNode* const box = FindBox();
            SceneNode* const nodes[] = {box};
            SceneSelectionChangedEvent::Emit(_scenes->GetActiveScene(), nodes);
            _selection.assign(std::begin(nodes), std::end(nodes));
        }

        SceneNode* FindBox() const {
            for (const auto& child : _scenes->GetActiveScene()->GetRootNode().GetChildren()) {
                if (child->GetName().ToStringView() == "Box") {
                    return child.Get();
                }
            }
            return nullptr;
        }

        IntrusivePtr<TargetRenderer> _renderer;
        IntrusivePtr<SceneManager> _scenes;
        IntrusivePtr<ViewportWidget> _viewport;
        FakeToolbar _toolbar;
        ViewportToolbarHandle _toolbarHandle;
        ImGuiTouchInput _touch;
        Receiver _receiver;
        Vector<SceneNode*> _selection;
        ImVec2 _finger{0.0f, 0.0f};
        ImVec2 _imageMin{0.0f, 0.0f};
        ImVec2 _imageCenter{0.0f, 0.0f};
    };

    TEST_F(ViewportTouchWidgetTest, AOneFingerDragPansTheCameraAndSelectsNothing) {
        ASSERT_FALSE(_toolbar.moved);

        FingerDown(_imageCenter);
        FingerMoveTo({_imageCenter.x + 80.0f, _imageCenter.y + 30.0f});
        EXPECT_TRUE(_toolbar.moved);
        FingerUp();

        EXPECT_TRUE(_receiver.clicks.empty());
        EXPECT_EQ(_receiver.boxes, 0) << "no rubber band by touch";
        EXPECT_TRUE(_toolbar.moved);
    }

    TEST_F(ViewportTouchWidgetTest, ATapIsOneEditClickAtTheReleaseAndNoneAtThePress) {
        FingerDown(_imageCenter);
        Frames(3);
        EXPECT_TRUE(_receiver.clicks.empty());

        FingerUp();

        ASSERT_EQ(_receiver.clicks.size(), 1u);
        EXPECT_EQ(_receiver.clicks[0].button, 0);
        EXPECT_NEAR(_receiver.clicks[0].x, _imageCenter.x - _imageMin.x, 1.0f);
        EXPECT_NEAR(_receiver.clicks[0].y, _imageCenter.y - _imageMin.y, 1.0f);
        EXPECT_FALSE(_toolbar.moved);
    }

    TEST_F(ViewportTouchWidgetTest, ATouchPressThatBeganOnTheMoveHandleOfTheGizmoPansNothing) {
        SelectBox();
        Frames(2);
        // The node's middle is (400, 400) of the target, and the image starts at _imageMin of the screen
        const ImVec2 handle{_imageMin.x + 400.0f, _imageMin.y + 400.0f};

        FingerDown(handle);
        FingerMoveTo({handle.x + 60.0f, handle.y});
        FingerUp();

        EXPECT_FALSE(_toolbar.moved) << "the handle's drag is the gizmo's";
        EXPECT_TRUE(_receiver.clicks.empty());
    }

    TEST_F(ViewportTouchWidgetTest, AQuickTapOnTheMoveHandleIsNoEditClick) {
        SelectBox();
        Frames(2);
        const ImVec2 handle{_imageMin.x + 400.0f, _imageMin.y + 400.0f};

        FingerDown(handle);
        FingerUp();

        EXPECT_TRUE(_receiver.clicks.empty());
    }

    TEST_F(ViewportTouchWidgetTest, TheSameDragWithNothingSelectedPansTheCamera) {
        const ImVec2 spot{_imageMin.x + 400.0f, _imageMin.y + 400.0f};

        FingerDown(spot);
        FingerMoveTo({spot.x + 60.0f, spot.y});
        FingerUp();

        EXPECT_TRUE(_toolbar.moved);
    }

    TEST_F(ViewportTouchWidgetTest, TwoFingersApartZoomTheImage) {
        FingerDown(_imageCenter);
        Frames(2);
        const float before = _toolbar.percent;
        ASSERT_GT(before, 0.0f);

        const ImVec2 secondStart{_imageCenter.x + 100.0f, _imageCenter.y};
        Emit(FingerEvent(SDL_EVENT_FINGER_DOWN, kSecond, secondStart));
        Frames(2);
        for (int i = 1; i <= 10; ++i) {
            Emit(FingerEvent(SDL_EVENT_FINGER_MOTION, kSecond, {secondStart.x + 10.0f * static_cast<float>(i), secondStart.y}));
            Frame();
        }

        EXPECT_GT(_toolbar.percent, before + kPercentTolerance);
        Emit(FingerEvent(SDL_EVENT_FINGER_UP, kSecond, secondStart));
        FingerUp();
        EXPECT_TRUE(_receiver.clicks.empty()) << "a pinch is no tap";
    }

    TEST_F(ViewportTouchWidgetTest, AMouseClickStillGoesAtThePress) {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        io.AddMousePosEvent(_imageCenter.x, _imageCenter.y);
        Drain();
        Frames(2);
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        Drain();

        EXPECT_EQ(_receiver.clicks.size(), 1u);
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        Drain();
        EXPECT_EQ(_receiver.clicks.size(), 1u);
    }

    TEST_F(ViewportTouchWidgetTest, TheChatLayoutDrawsNoToolbarNoHandleAndNoRubberBandAndAClickStillPicks) {
        BarProbe toolbarRows;
        const PanelBarHandle rows = PanelBarsRegistry::GetInstance().Register("ViewportToolbarPanel", toolbarRows);
        SelectBox();
        Frames(2);
        ASSERT_GT(toolbarRows.draws, 0);
        MouseDrag({_imageMin.x + 700.0f, _imageMin.y + 100.0f}, {_imageMin.x + 760.0f, _imageMin.y + 160.0f});
        ASSERT_EQ(_receiver.boxes, 1) << "the Desktop layout draws a rubber band";

        SetActiveEditorLayout(EditorLayoutKind::Chat);
        Frames(3);
        const ImGuiWindow* const window = ImGui::FindWindowByName(kViewport);
        const ImVec2 imageMin = window->ContentRegionRect.Min;
        const ImVec2 handle{imageMin.x + 400.0f, imageMin.y + 400.0f};
        toolbarRows.draws = 0;
        _receiver.clicks.clear();
        _receiver.transforms = 0;

        MouseDrag(handle, {handle.x + 60.0f, handle.y});
        EXPECT_EQ(_receiver.transforms, 0) << "no handle moves the node";
        EXPECT_EQ(_receiver.clicks.size(), 1u) << "the press on the node picks it";
        MouseDrag({imageMin.x + 700.0f, imageMin.y + 100.0f}, {imageMin.x + 760.0f, imageMin.y + 160.0f});
        EXPECT_EQ(_receiver.boxes, 1);
        EXPECT_EQ(toolbarRows.draws, 0);

        // A tap clicks, and a finger's drag pans: the same spot of the screen is another pixel of the target afterwards
        const ImVec2 spot{imageMin.x + 700.0f, imageMin.y + 100.0f};
        _receiver.clicks.clear();
        FingerDown(spot);
        FingerUp();
        FingerDown(spot);
        FingerMoveTo({spot.x + 80.0f, spot.y});
        FingerUp();
        FingerDown(spot);
        FingerUp();
        ASSERT_EQ(_receiver.clicks.size(), 2u);
        EXPECT_NEAR(_receiver.clicks[1].x, _receiver.clicks[0].x - 80.0f, 2.0f);
        SetActiveEditorLayout(EditorLayoutKind::Desktop);
    }

    TEST_F(ViewportTouchWidgetTest, ATouchDragInThePlayModeReachesTheGameAndMovesNoCamera) {
        CoreManager::GetPlaySession().Reset();
        _toolbar.mode = ViewportInputMode::Play;
        Frames(2);

        FingerDown(_imageCenter);
        FingerMoveTo({_imageCenter.x + 60.0f, _imageCenter.y + 20.0f});
        FingerUp();

        EXPECT_EQ(_receiver.gameDowns, 1);
        EXPECT_GT(_receiver.gameMotions, 0);
        EXPECT_FALSE(_toolbar.moved);
        EXPECT_TRUE(_receiver.clicks.empty());
    }

}  // namespace BECore::Tests
