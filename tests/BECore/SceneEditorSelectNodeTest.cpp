// What selects a node of the Scene Editor from outside its window: `sceneEditor.selectNode`, which changes nothing for a path that names no node, and the
// viewport, the dialogs and the requests, also before the window was ever drawn.

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/SceneEditor/SceneDialogEvents.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kScenes = R"(<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Board"><children><node name="Cell"/><node name="Cell"/></children></node>
    <node name="Tile"><components><component type="TransformComponent" x="100" y="100"/><component type="RectComponent" width="50" height="50"/><component type="QuadRendererComponent"/></components></node>
    <node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel"/></elements></component></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        class SelectionRecorder : public SubscriptionHolder {
        public:
            SelectionRecorder() {
                Subscribe<SceneNodeSelectedEvent, &SelectionRecorder::OnSelected>(this);
                Subscribe<EditorToastEvent, &SelectionRecorder::OnToast>(this);
            }

            Vector<const SceneNode*> selected;
            size_t warnings = 0;

        private:
            void OnSelected(const SceneNodeSelectedEvent& event) {
                selected.push_back(event.node);
            }

            void OnToast(const EditorToastEvent& event) {
                warnings += event.level == ToastLevel::Warning ? 1 : 0;
            }
        };

        class SceneEditorSelectNodeTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                CoreManager::GetSceneEditHistory().Clear();
                XmlDeserializer scenes;
                ASSERT_TRUE(scenes.LoadFromString(kScenes));
                _scenes = LoadTestScenes(scenes);
                _scenes->Initialize();
                _scenes->SetActiveScene("Main"_intern);
                EngineEnvironment::UseSceneManager(_scenes);

                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = ImVec2(1280.0f, 720.0f);
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                io.Fonts->AddFontDefault();

                ASSERT_NO_FATAL_FAILURE(MakeEditor());
                Frames();
            }

            void MakeEditor() {
                _editor.Reset();
                _editor = New<SceneEditorWidget>();
                _editor->SetControlService(_service);
                XmlDeserializer widgetConfig;
                ASSERT_TRUE(_editor->Initialize(widgetConfig));
            }

            /// An editor whose window is closed and was never drawn, as in a layout without it
            void MakeClosedEditor() {
                ASSERT_NO_FATAL_FAILURE(MakeEditor());
                _editor->SetOpen(false);
            }

            /// The names of the selected nodes once the window has been drawn
            [[nodiscard]] Vector<String> SelectedAfterOpening() {
                Frames();
                _editor->SetOpen(true);
                Frames();
                Vector<String> names;
                for (const SceneSelectedNode& node : _editor->ReadSelection().nodes) {
                    names.push_back(node.name);
                }
                return names;
            }

            [[nodiscard]] Scene& Main() const {
                return Require(_scenes->GetActiveScene());
            }

            [[nodiscard]] SceneNode& TopNode(size_t at) const {
                return *Main().GetRootNode().GetChildren()[at];
            }

            void TearDown() override {
                _editor.Reset();
                ImGui::DestroyContext();
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
                CoreManager::GetSceneEditHistory().Clear();
            }

            void Frames() {
                for (int i = 0; i < 3; ++i) {
                    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
                    ImGui::NewFrame();
                    _editor->Update();
                    ImGui::Render();
                }
            }

            void Select(StringView path) {
                EditorCommandEvent::Emit(EditorCommandIds::kSceneEditorSelectNode, String(path));
                Frames();
            }

            /// The second of the two children named Cell
            [[nodiscard]] const SceneNode* SecondCell() const {
                return _scenes->GetActiveScene()->GetRootNode().GetChildren().front()->GetChildren().back().Get();
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _scenes;
            IntrusivePtr<SceneEditorWidget> _editor;
            SelectionRecorder _sent;
        };

        const Vector<String> kTile{String("Tile")};
        const Vector<String> kHud{String("Hud")};

    }  // namespace

    TEST_F(SceneEditorSelectNodeTest, TheNodeOfAPathIsSelectedAndTheClosedEditorOpens) {
        _editor->SetOpen(false);
        Frames();

        Select("Board/Cell[1]");

        EXPECT_TRUE(_editor->IsOpen());
        ASSERT_FALSE(_sent.selected.empty());
        EXPECT_EQ(_sent.selected.back(), SecondCell());
        EXPECT_EQ(_sent.warnings, 0u);
    }

    TEST_F(SceneEditorSelectNodeTest, APathWithNoNodeIsOneWarningAndLeavesTheSelection) {
        Select("Board/Cell[1]");
        const size_t announced = _sent.selected.size();

        Select("Board/Gem");

        EXPECT_EQ(_sent.selected.size(), announced);
        EXPECT_EQ(_sent.warnings, 1u);
    }

    TEST_F(SceneEditorSelectNodeTest, AClickInTheViewportOfANeverDrawnEditorStaysSelected) {
        ASSERT_NO_FATAL_FAILURE(MakeClosedEditor());

        ViewportEditClickEvent::Emit(101.0f, 101.0f, uint8_t{0});

        EXPECT_EQ(SelectedAfterOpening(), kTile);
    }

    TEST_F(SceneEditorSelectNodeTest, ABoxSelectionOfANeverDrawnEditorStays) {
        ASSERT_NO_FATAL_FAILURE(MakeClosedEditor());

        ViewportBoxSelectEvent::Emit(60.0f, 60.0f, 160.0f, 160.0f);

        EXPECT_EQ(SelectedAfterOpening(), kTile);
    }

    TEST_F(SceneEditorSelectNodeTest, AUIElementRequestOfANeverDrawnEditorStays) {
        ASSERT_NO_FATAL_FAILURE(MakeClosedEditor());
        SceneNode& hud = TopNode(2);
        const UIElement& panel = *Require(hud.GetComponent<UICanvasComponent>()).GetRoot().children.front();

        SelectUIElementRequestEvent::Emit(&Main(), &hud, &panel);

        EXPECT_EQ(SelectedAfterOpening(), kHud);
        EXPECT_EQ(_editor->ReadSelection().uiName, "Panel");
    }

    TEST_F(SceneEditorSelectNodeTest, AnAssetDroppedOnANeverDrawnEditorStaysSelected) {
        ASSERT_NO_FATAL_FAILURE(MakeClosedEditor());

        ViewportAssetDropEvent::Emit(AssetKind::Sound, "assets/drop.wav"_intern, 10.0f, 10.0f);

        EXPECT_EQ(SelectedAfterOpening(), (Vector<String>{String("drop")}));
    }

    TEST_F(SceneEditorSelectNodeTest, ANodeAddedOrMadeAFileWhileTheEditorWasNeverDrawnStaysSelected) {
        ASSERT_NO_FATAL_FAILURE(MakeClosedEditor());
        SceneNodeAddedEvent::Emit(&Main(), &Main().GetRootNode(), &TopNode(1));
        EXPECT_EQ(SelectedAfterOpening(), kTile);

        ASSERT_NO_FATAL_FAILURE(MakeClosedEditor());
        SceneNodeFileMadeEvent::Emit(&Main(), &TopNode(2));
        EXPECT_EQ(SelectedAfterOpening(), kHud);
    }

}  // namespace BECore::Tests
