// Delete and Backspace over the viewport and the Scene Editor window: what they take, what they leave, and where they are not read.

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/ViewportWidgetHarness.h>
#include <Common/ControlTestSupport.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/SceneEditor/SceneSelection.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kTreeScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Board">
      <components><component type="TransformComponent"/><component type="RectComponent" width="40" height="40"/><component type="QuadRendererComponent"/></components>
      <children><node name="Cell"><components><component type="TransformComponent"/><component type="RectComponent" width="10" height="10"/><component type="QuadRendererComponent"/></components></node></children>
    </node>
    <node name="Token"><components><component type="TransformComponent" x="200"/><component type="RectComponent" width="20" height="20"/><component type="QuadRendererComponent"/></components></node>
    <node name="Stone"><components><component type="TransformComponent" x="400"/><component type="RectComponent" width="20" height="20"/><component type="QuadRendererComponent"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// The Info toasts the editor showed
        class DeleteToasts : public SubscriptionHolder {
        public:
            DeleteToasts() {
                Subscribe<EditorToastEvent, &DeleteToasts::OnToast>(this);
            }

            int count = 0;

        private:
            void OnToast(const EditorToastEvent& event) {
                count += event.level == ToastLevel::Info ? 1 : 0;
            }
        };

        class DeleteRequests : public SubscriptionHolder {
        public:
            DeleteRequests() {
                Subscribe<ViewportDeleteRequestEvent, &DeleteRequests::OnRequest>(this);
            }

            int count = 0;

        private:
            void OnRequest(const ViewportDeleteRequestEvent&) {
                ++count;
            }
        };

        class SceneEditorDeleteKeyTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                History().Clear();
                CoreManager::GetPlaySession().BeginEditing();
                CoreManager::GetRendererManager().SetRenderer(New<RecordingRenderer>());
                XmlDeserializer scenes;
                ASSERT_TRUE(scenes.LoadFromString(kTreeScenesXml));
                _scenes = New<SceneManager>();
                _scenes->Deserialize(scenes);
                ASSERT_FALSE(scenes.HasErrors());
                _scenes->Initialize();
                _scenes->SetActiveScene("Main"_intern);
                // The rubber band reads the view of the last draw
                _scenes->DrawAll();
                EngineEnvironment::UseSceneManager(_scenes);

                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                io.ConfigMacOSXBehaviors = false;
                io.Fonts->AddFontDefault();

                _editor = New<SceneEditorWidget>();
                _editor->SetControlService(_service);
                XmlDeserializer widgetConfig;
                ASSERT_TRUE(_editor->Initialize(widgetConfig));
                Frames(3);
            }

            void TearDown() override {
                _editor.Reset();
                ImGui::DestroyContext();
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
                History().Clear();
            }

            static SceneEditHistory& History() {
                return CoreManager::GetSceneEditHistory();
            }

            void Frame() {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                ImGui::SetNextWindowPos({0.0f, 0.0f});
                _editor->Update();
                if (_typing) {
                    ImGui::Begin(kSceneEditorWindowName);
                    ImGui::SetKeyboardFocusHere();
                    ImGui::InputText("##field", _text.data(), _text.size());
                    ImGui::End();
                }
                ImGui::Render();
            }

            void Frames(int count) {
                for (int i = 0; i < count; ++i) {
                    Frame();
                }
            }

            void PressKey(ImGuiKey key) {
                for (const bool down : {true, false}) {
                    ImGui::GetIO().AddKeyEvent(key, down);
                    Frames(2);
                }
            }

            /// The focus where a pick in the viewport leaves it
            void FocusEditor() {
                ImGui::SetWindowFocus(kSceneEditorWindowName);
                Frames(2);
            }

            void FocusHierarchy() {
                for (ImGuiWindow* const window : ImGui::GetCurrentContext()->Windows) {
                    if (StringView(window->Name).find("##hierarchy") != StringView::npos) {
                        ImGui::FocusWindow(window);
                    }
                }
                Frames(2);
            }

            /// A rubber band over every node, in the order of the tree
            void SelectAll() {
                ViewportBoxSelectEvent::Emit(-1000.0f, -1000.0f, 1000.0f, 1000.0f);
                Frames(3);
            }

            [[nodiscard]] Scene& ActiveScene() {
                return Require(_scenes->GetActiveScene());
            }

            [[nodiscard]] bool Exists(StringView name) {
                return FindNodeBelow(ActiveScene().GetRootNode(), name) != nullptr;
            }

            [[nodiscard]] static size_t StepCount() {
                return History().GetSteps().GetStepCount();
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _scenes;
            IntrusivePtr<SceneEditorWidget> _editor;
            Array<char, 16> _text{};
            bool _typing = false;
        };

        class ViewportDeleteKeyTest : public ViewportWidgetHarness {
        protected:
            /// A frame with the focus given to @p window, which may be one beside the Viewport; with @p typing a text field of it is active
            void FrameFocused(const char* window, bool focus, bool typing) {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                ImGui::SetNextWindowPos({0.0f, 0.0f});
                _viewport->Update();
                ImGui::SetNextWindowPos({900.0f, 0.0f}, ImGuiCond_Once);
                ImGui::Begin(window);
                if (typing) {
                    ImGui::SetKeyboardFocusHere();
                    ImGui::InputText("##field", _text.data(), _text.size());
                }
                ImGui::End();
                if (focus) {
                    ImGui::SetWindowFocus(window);
                }
                ImGui::Render();
            }

            /// The requests one press of @p key sends while @p window holds the focus
            int Press(const char* window, ImGuiKey key, bool typing = false) {
                FrameFocused(window, true, typing);
                FrameFocused(window, false, typing);
                FrameFocused(window, false, typing);
                const int before = _requests.count;
                ImGui::GetIO().AddKeyEvent(key, true);
                FrameFocused(window, false, typing);
                ImGui::GetIO().AddKeyEvent(key, false);
                FrameFocused(window, false, typing);
                return _requests.count - before;
            }

            DeleteRequests _requests;
            Array<char, 16> _text{};
        };

    }  // namespace

    TEST_F(SceneEditorDeleteKeyTest, EverySelectedNodeThatMayGoGoesAsOneStep) {
        SelectAll();
        Require(FindNodeBelow(ActiveScene().GetRootNode(), "Stone")).SetEditorFlags(EditorFlags::Locked);
        FocusEditor();
        PressKey(ImGuiKey_Delete);

        EXPECT_FALSE(Exists("Board"));
        EXPECT_FALSE(Exists("Cell")) << "it goes with its parent";
        EXPECT_FALSE(Exists("Token"));
        EXPECT_TRUE(Exists("Stone")) << "a locked node stays";
        EXPECT_FALSE(_editor->GetInspected().hasSelection);
        EXPECT_EQ(StepCount(), 1u);

        EditorCommandEvent::Emit(EditorCommandIds::kEditUndo);
        Frames(3);
        EXPECT_TRUE(Exists("Board"));
        EXPECT_TRUE(Exists("Cell"));
        EXPECT_TRUE(Exists("Token"));
        EXPECT_EQ(StepCount(), 1u);
    }

    TEST_F(SceneEditorDeleteKeyTest, TheViewportsRequestDeletesAndTheRootStays) {
        DeleteToasts toasts;
        FocusEditor();
        ViewportDeleteRequestEvent::Emit();
        Frames(2);
        EXPECT_EQ(toasts.count, 1) << "nothing is selected";

        SelectSceneNodeRequestEvent::Emit(&ActiveScene(), &ActiveScene().GetRootNode());
        Frames(3);
        ASSERT_TRUE(_editor->GetInspected().hasSelection);
        ViewportDeleteRequestEvent::Emit();
        Frames(2);
        EXPECT_EQ(toasts.count, 2) << "the root may not be deleted";
        EXPECT_EQ(StepCount(), 0u);
        EXPECT_TRUE(Exists("Board"));

        SelectAll();
        ViewportDeleteRequestEvent::Emit();
        Frames(2);
        EXPECT_FALSE(Exists("Board"));
        EXPECT_FALSE(Exists("Stone"));
        EXPECT_EQ(StepCount(), 1u);
        EXPECT_EQ(toasts.count, 2);
    }

    TEST_F(SceneEditorDeleteKeyTest, TheFocusedHierarchyDeletesItsOwnNodeAlone) {
        SelectAll();
        FocusHierarchy();
        PressKey(ImGuiKey_Backspace);

        EXPECT_FALSE(Exists("Stone")) << "the primary node";
        EXPECT_TRUE(Exists("Token")) << "the window's key would have taken it too";
        EXPECT_TRUE(Exists("Board"));
        EXPECT_EQ(StepCount(), 1u);
    }

    TEST_F(SceneEditorDeleteKeyTest, NothingIsDeletedWhileATextFieldIsActive) {
        SelectAll();
        FocusEditor();
        _typing = true;
        Frames(3);
        PressKey(ImGuiKey_Backspace);
        PressKey(ImGuiKey_Delete);

        EXPECT_TRUE(Exists("Stone"));
        EXPECT_EQ(StepCount(), 0u);
    }

    TEST_F(ViewportDeleteKeyTest, TheKeysOfTheFocusedViewportAskForADeletion) {
        EXPECT_EQ(Press(kViewport, ImGuiKey_Delete), 1);
        EXPECT_EQ(Press(kViewport, ImGuiKey_Backspace), 1);
        EXPECT_EQ(Press(kViewport, ImGuiKey_Delete, true), 0) << "a text field has the key";
        EXPECT_EQ(Press("Chat", ImGuiKey_Delete), 0);

        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        EXPECT_EQ(Press(kViewport, ImGuiKey_Delete), 0);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);

        MouseMoveTo(_imageCenter);
        MouseButton(true);
        EXPECT_EQ(Press(kViewport, ImGuiKey_Delete), 0) << "a held button is a drag";
        MouseButton(false);
        EXPECT_EQ(Press(kViewport, ImGuiKey_Delete), 1);
    }

}  // namespace BECore::Tests
