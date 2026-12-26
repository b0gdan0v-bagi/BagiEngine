#pragma once

// A ViewportWidget over a scene of one node, in an ImGui context with no backend: ImGui's own queue carries the mouse and the first finger (the synthesized touch
// mouse, stepped through the touch adapter as ImGuiWidget does) and SDL finger events, emitted as the application does, carry the second one.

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
#include <Widgets/ImGuiTouchInput.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Viewport/ViewportToolbarState.h>
#include <Widgets/Viewport/ViewportWidget.h>
#include <algorithm>
#include <cmath>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    inline constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
    inline constexpr float kFrameSeconds = 1.0f / 60.0f;
    inline constexpr const char* kViewport = "Viewport";
    inline constexpr int kMaxDrainFrames = 30;
    inline constexpr float kStepUnits = 6.0f;
    inline constexpr SDL_TouchID kScreen = 5;
    inline constexpr SDL_WindowID kWindow = 1;
    inline constexpr SDL_FingerID kFirst = 21;
    inline constexpr SDL_FingerID kSecond = 22;
    inline constexpr float kPercentTolerance = 0.5f;

    /// A square node whose middle is a known distance from the image's corner: the node gizmo's move handle sits there
    inline constexpr const char* kScenesXml = R"(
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
    class ViewportFakeToolbar final : public DefaultViewportToolbar {
    public:
        [[nodiscard]] ViewportInputMode GetInputMode() const override {
            return mode;
        }

        [[nodiscard]] ViewportGizmoSettings GetGizmoSettings() const override {
            return gizmo;
        }

        void PublishCamera(float zoomPercent, bool isMoved) override {
            percent = zoomPercent;
            moved = isMoved;
        }

        void SetTool(Gizmo::Tool chosen) override {
            tool = chosen;
        }

        Optional<Gizmo::Tool> tool;  ///< the last one a key asked for
        ViewportGizmoSettings gizmo;
        ViewportInputMode mode = ViewportInputMode::Edit;
        float percent = 0.0f;
        bool moved = false;
    };

    class ViewportImageTarget final : public IRenderTarget {
    public:
        ViewportImageTarget(uint32_t width, uint32_t height) : _width(width), _height(height) {}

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
            return const_cast<ViewportImageTarget*>(this);
        }

    private:
        uint32_t _width;
        uint32_t _height;
    };

    class ViewportRenderer final : public RecordingRenderer {
    public:
        IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override {
            return New<ViewportImageTarget>(width, height);
        }

        void UnsetRenderTarget() override {
            callsInPass = calls.size();
            RecordingRenderer::UnsetRenderTarget();
        }

        size_t callsInPass = 0;  ///< how many draws had been made when the last pass ended
    };

    inline SDL_Event FingerEvent(SDL_EventType type, SDL_FingerID id, ImVec2 at) {
        SDL_Event event{};
        event.tfinger.type = type;
        event.tfinger.touchID = kScreen;
        event.tfinger.fingerID = id;
        event.tfinger.windowID = kWindow;
        event.tfinger.x = at.x / kDisplaySize.x;
        event.tfinger.y = at.y / kDisplaySize.y;
        return event;
    }

    class ViewportWidgetHarness : public ::testing::Test {
    protected:
        /// The scenes of the fixture, "Main" the active one
        [[nodiscard]] virtual const char* ScenesXml() const {
            return kScenesXml;
        }

        /// Widgets that share the frames of the viewport, after it as WidgetsConfig.xml has them
        virtual void UpdateOtherWidgets() {}

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = New<ViewportRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            XmlDeserializer scenes;
            ASSERT_TRUE(scenes.LoadFromString(ScenesXml()));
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
            UpdateOtherWidgets();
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

        void MouseMoveTo(ImVec2 to) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
            io.AddMousePosEvent(to.x, to.y);
            Drain();
            Frames(2);
        }

        void MouseButton(bool down) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, down);
            Drain();
            Frames(2);
        }

        /// A drag of the left button of a mouse from @p from to @p to
        void MouseDrag(ImVec2 from, ImVec2 to) {
            MouseMoveTo(from);
            MouseButton(true);
            MouseMoveTo(to);
            MouseButton(false);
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

        IntrusivePtr<ViewportRenderer> _renderer;
        IntrusivePtr<SceneManager> _scenes;
        IntrusivePtr<ViewportWidget> _viewport;
        ViewportFakeToolbar _toolbar;
        ViewportToolbarHandle _toolbarHandle;
        ImGuiTouchInput _touch;
        Vector<SceneNode*> _selection;
        ImVec2 _finger{0.0f, 0.0f};
        ImVec2 _imageMin{0.0f, 0.0f};
        ImVec2 _imageCenter{0.0f, 0.0f};
    };

}  // namespace BECore::Tests
