// `sceneEditor.selectNode`: the node a path names is selected, also with the Scene Editor closed, and a path that names none changes nothing.

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kScenes = R"(<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes><node name="Board"><children><node name="Cell"/><node name="Cell"/></children></node></nodes></scene>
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
                _scenes = New<SceneManager>();
                _scenes->Deserialize(scenes);
                _scenes->Initialize();
                _scenes->SetActiveScene("Main"_intern);
                EngineEnvironment::UseSceneManager(_scenes);

                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = ImVec2(1280.0f, 720.0f);
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                io.Fonts->AddFontDefault();

                _editor = New<SceneEditorWidget>();
                _editor->SetControlService(_service);
                XmlDeserializer widgetConfig;
                ASSERT_TRUE(_editor->Initialize(widgetConfig));
                Frames();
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

}  // namespace BECore::Tests
