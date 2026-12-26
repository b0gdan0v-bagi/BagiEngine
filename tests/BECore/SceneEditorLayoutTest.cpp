// The Scene Editor at the width of a docked column: the hierarchy above the inspector, both as wide as the window, and the border between them dragged.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/SceneEditor/SceneSelection.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kLayoutScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Board"><components><component type="TransformComponent"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        /// The editor's left column at the start layout
        constexpr ImVec2 kColumnSize{315.0f, 700.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr float kDragPixels = 80.0f;
        constexpr StringView kInspectorAsset = "SceneInspectorPanel";

        class SceneEditorLayoutTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                History().Clear();
                CoreManager::GetPlaySession().BeginEditing();
                CoreManager::GetRendererManager().SetRenderer(New<RecordingRenderer>());
                _dir = TestTempDirectory("scene_editor_layout");
                MakeEmptyDirectory(_dir);
                const Path shipped = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / Format("{}.xml", kInspectorAsset);
                WriteFile(_dir / Format("{}.xml", kInspectorAsset), ReadFile(shipped));
                ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
                _config.Initialize();

                XmlDeserializer scenes;
                ASSERT_TRUE(scenes.LoadFromString(kLayoutScenesXml));
                _scenes = New<SceneManager>();
                _scenes->Deserialize(scenes);
                ASSERT_FALSE(scenes.HasErrors());
                _scenes->Initialize();
                _scenes->SetActiveScene("Main"_intern);
                EngineEnvironment::UseSceneManager(_scenes);

                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                _fonts = LoadImGuiFonts(io, _buffers);
                SetActiveImGuiFonts(_fonts);
                ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
                _index.Arm(*ImGui::GetCurrentContext());

                _inspector = New<AssetPanelWidget>();
                _inspector->SetConfigManager(_config);
                _inspector->SetAsset(kInspectorAsset);
                const UniquePtr<IDeserializer> asset = _config.CreateDeserializer(PoolString::Intern(kInspectorAsset));
                ASSERT_TRUE(asset);
                ASSERT_TRUE(_inspector->Initialize(*asset));

                _editor = New<SceneEditorWidget>();
                _editor->SetControlService(_service);
                XmlDeserializer widgetConfig;
                ASSERT_TRUE(_editor->Initialize(widgetConfig));
                Frames(2);
                ImGui::SetWindowSize(kSceneEditorWindowName, kColumnSize);
                SelectSceneNodeRequestEvent::Emit(&ActiveScene(), &Node("Board"));
                Frames(4);
            }

            void TearDown() override {
                _editor.Reset();
                _inspector.Reset();
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
                History().Clear();
                RemoveDirectory(_dir);
            }

            static SceneEditHistory& History() {
                return CoreManager::GetSceneEditHistory();
            }

            void Frames(int count) {
                for (int i = 0; i < count; ++i) {
                    ImGui::GetIO().DeltaTime = kFrameSeconds;
                    ImGui::NewFrame();
                    _inspector->Update();
                    ImGui::SetNextWindowPos({0.0f, 0.0f});
                    _editor->Update();
                    ImGui::Render();
                }
            }

            [[nodiscard]] Scene& ActiveScene() {
                return Require(_scenes->GetActiveScene());
            }

            [[nodiscard]] SceneNode& Node(StringView name) {
                return Require(FindNodeBelow(ActiveScene().GetRootNode(), name));
            }

            [[nodiscard]] static const ImGuiWindow* Editor() {
                return ImGui::FindWindowByName(kSceneEditorWindowName);
            }

            /// The child of the editor's window begun with the name @p name, null when there is none
            [[nodiscard]] static const ImGuiWindow* Child(StringView name) {
                for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
                    if (window->ParentWindow == Editor() && StringView(window->Name).find(name) != StringView::npos) {
                        return window;
                    }
                }
                return nullptr;
            }

            ControlService _service;
            ImGuiItemIndex _index;
            Path _dir;
            FileSystem _fileSystem;
            ConfigManager _config{_fileSystem};
            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            IntrusivePtr<SceneManager> _scenes;
            IntrusivePtr<AssetPanelWidget> _inspector;
            IntrusivePtr<SceneEditorWidget> _editor;
        };

    }  // namespace

    TEST_F(SceneEditorLayoutTest, TheInspectorStandsUnderTheHierarchyAndBothTakeTheWidthOfTheWindow) {
        const ImGuiWindow* const editor = Editor();
        const ImGuiWindow* const hierarchy = Child("##hierarchy");
        const ImGuiWindow* const inspector = Child("##inspector");
        ASSERT_NE(editor, nullptr);
        ASSERT_NE(hierarchy, nullptr);
        ASSERT_NE(inspector, nullptr);

        EXPECT_GE(inspector->Pos.y, hierarchy->Pos.y + hierarchy->Size.y);
        EXPECT_FLOAT_EQ(hierarchy->Size.x, editor->WorkRect.GetWidth());
        EXPECT_FLOAT_EQ(inspector->Size.x, editor->WorkRect.GetWidth());
        EXPECT_FLOAT_EQ(editor->ScrollMax.y, 0.0f) << "the two fill the window and no more";

        bool found = false;
        for (const ImGuiItemRecord& item : _index.Items()) {
            if (item.MatchesLabel("##node_name")) {
                found = true;
                EXPECT_TRUE(item.visible);
                EXPECT_GE(item.minX, inspector->Pos.x);
                EXPECT_LE(item.maxX, inspector->Pos.x + inspector->Size.x);
            }
        }
        EXPECT_TRUE(found);
    }

    TEST_F(SceneEditorLayoutTest, ADragOfTheBorderBetweenThemMovesHeightFromOneToTheOtherAndLeavesEachSomeRows) {
        const ImGuiWindow* const hierarchy = Child("##hierarchy");
        const ImGuiWindow* const inspector = Child("##inspector");
        ASSERT_NE(hierarchy, nullptr);
        ASSERT_NE(inspector, nullptr);
        const float before = hierarchy->Size.y;
        const float inspectorBefore = inspector->Size.y;
        ImGuiIO& io = ImGui::GetIO();
        const auto dragBorder = [&](float by) {
            const ImVec2 grip(hierarchy->Pos.x + hierarchy->Size.x * 0.5f, hierarchy->Pos.y + hierarchy->Size.y - 1.0f);
            io.AddMousePosEvent(grip.x, grip.y);
            Frames(2);
            io.AddMouseButtonEvent(0, true);
            Frames(2);
            io.AddMousePosEvent(grip.x, grip.y + by);
            Frames(2);
            io.AddMouseButtonEvent(0, false);
            Frames(2);
        };

        dragBorder(kDragPixels);
        EXPECT_NEAR(hierarchy->Size.y, before + kDragPixels, 2.0f);
        EXPECT_NEAR(inspector->Size.y, inspectorBefore - kDragPixels, 2.0f);

        const float fewRows = ImGui::GetFrameHeight() * 3.0f;
        dragBorder(kColumnSize.y);
        EXPECT_GT(inspector->Size.y, fewRows);
        dragBorder(-kColumnSize.y);
        EXPECT_GT(hierarchy->Size.y, fewRows);
    }

}  // namespace BECore::Tests
