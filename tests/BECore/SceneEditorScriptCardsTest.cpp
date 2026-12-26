// The cards of a node that holds several scripts, drawn by the Scene Editor and its inspector bar over a scene of this process, in an ImGui context with no
// backend: what a card does, it does to its own script.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <LuauHost/ScriptComponent.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 1600.0f};
        constexpr ImVec2 kEditorSize{1200.0f, 1500.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr StringView kInspectorAsset = "SceneInspectorPanel";

        constexpr StringView kFirstCard = "ScriptComponent (scripts/a.luau)###card";
        constexpr StringView kSecondCard = "ScriptComponent (scripts/b.luau)###card";
        constexpr StringView kMenuButton = "##card_menu";
        constexpr StringView kEnabledBox = "##card_enabled";
        constexpr StringView kScriptType = "ScriptComponent";

        constexpr StringView kNodes = R"(<node name="Hero"><components><component type="TransformComponent"/>)"
                                      R"(<component type="ScriptComponent" script="scripts/a.luau"/><component type="ScriptComponent" script="scripts/b.luau"/></components></node>)";

        class SceneEditorScriptCardsTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                History().Clear();
                CoreManager::GetPlaySession().Reset();
                _dir = TestTempDirectory("script_cards");
                MakeEmptyDirectory(_dir);
                const Path panels = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
                WriteFile(_dir / Format("{}.xml", kInspectorAsset), ReadFile(panels / Format("{}.xml", kInspectorAsset)));
                const String sceneText = SceneConfigText(kNodes);
                WriteFile(_dir / "SceneConfig.xml", sceneText);
                ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
                _config.Initialize();
                XmlDocument document;
                ASSERT_TRUE(document.LoadFromString(sceneText.c_str()));
                const NodeFileLoader loader = MakeDirectoryNodeLoader(_dir);
                _manager = LoadSceneManager(document.GetRoot(), loader);
                _manager->Initialize();
                EngineEnvironment::UseSceneManager(_manager);
                CoreManager::GetPlaySession().BeginEditing();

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
                const UniquePtr<IDeserializer> barConfig = _config.CreateDeserializer(PoolString::Intern(kInspectorAsset));
                ASSERT_TRUE(barConfig);
                ASSERT_TRUE(_inspector->Initialize(*barConfig));
                _editor = New<SceneEditorWidget>();
                _editor->SetConfigManager(_config);
                XmlDeserializer widgetConfig;
                ASSERT_TRUE(_editor->Initialize(widgetConfig));
                Frame();
                ImGui::SetWindowSize("Scene Editor", kEditorSize);
                SelectSceneNodeRequestEvent::Emit(&ActiveScene(), &Hero());
                Settle();
            }

            void TearDown() override {
                TouchHighlights::GetInstance().Reset();
                _editor.Reset();
                _inspector.Reset();
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                History().Clear();
                RemoveDirectory(_dir);
            }

            static SceneEditHistory& History() {
                return CoreManager::GetSceneEditHistory();
            }

            void Frame() {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                _inspector->Update();
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                _editor->Update();
                ImGui::Render();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    Frame();
                }
            }

            /// The visible item whose label holds @p part; with @p row the one that stands at that height
            [[nodiscard]] const ImGuiItemRecord* Find(StringView part, Optional<float> row = {}) const {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label).find(part) != StringView::npos && (!row || item.minY == *row)) {
                        return &item;
                    }
                }
                return nullptr;
            }

            void Click(StringView part, Optional<float> row = {}) {
                Settle();
                const ImGuiItemRecord* const item = Find(part, row);
                ASSERT_NE(item, nullptr) << "no item " << String(part).c_str();
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(item->CenterX(), item->CenterY());
                Frame();
                io.AddMouseButtonEvent(0, true);
                Frame();
                io.AddMouseButtonEvent(0, false);
                Settle();
            }

            /// Clicks the control of this label on the header row of @p card
            void ClickOnHeader(StringView card, StringView control) {
                Settle();
                const ImGuiItemRecord* const header = Find(card);
                ASSERT_NE(header, nullptr) << "no card " << String(card).c_str();
                Click(control, header->minY);
            }

            [[nodiscard]] Scene& ActiveScene() {
                return Require(_manager->GetActiveScene());
            }

            [[nodiscard]] SceneNode& Hero() {
                return Require(FindNodeBelow(ActiveScene().GetRootNode(), "Hero"));
            }

            /// The script components of `Hero`, in node order
            [[nodiscard]] Vector<ScriptComponent*> Scripts() {
                Vector<ScriptComponent*> scripts;
                for (const IntrusivePtr<IComponent>& component : Hero().GetComponents()) {
                    if (component->GetTypeMeta().typeName == kScriptType) {
                        scripts.push_back(static_cast<ScriptComponent*>(component.Get()));
                    }
                }
                return scripts;
            }

            [[nodiscard]] Vector<String> Files() {
                Vector<String> files;
                for (const ScriptComponent* script : Scripts()) {
                    files.push_back(script->_script);
                }
                return files;
            }

            Path _dir;
            FileSystem _fileSystem;
            ConfigManager _config{_fileSystem};
            IntrusivePtr<SceneManager> _manager;
            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            IntrusivePtr<AssetPanelWidget> _inspector;
            IntrusivePtr<SceneEditorWidget> _editor;
        };

        const Vector<String> kBothFiles{"scripts/a.luau", "scripts/b.luau"};

    }  // namespace

    TEST_F(SceneEditorScriptCardsTest, RemoveTakesTheScriptOfItsCardAndNoOther) {
        ASSERT_NO_FATAL_FAILURE(ClickOnHeader(kSecondCard, kMenuButton));
        ASSERT_NO_FATAL_FAILURE(Click("Remove"));

        EXPECT_EQ(Files(), (Vector<String>{"scripts/a.luau"}));
        EXPECT_EQ(Find(kSecondCard), nullptr);
        ASSERT_EQ(History().Undo(ActiveScene()), EditResult::Applied);
        EXPECT_EQ(Files(), kBothFiles);
    }

    TEST_F(SceneEditorScriptCardsTest, MoveUpPutsTheScriptAheadAsOneStepAndDropsTheMarksThatNamedAPlace) {
        ControlService service;
        const IntrusivePtr<ControlClient> agent = service.OpenLocalClient("agent");
        TouchHighlights& highlights = TouchHighlights::GetInstance();
        highlights.Connect(service.Touches());
        const uint64_t hero = Hero().GetRuntimeId();
        service.ReportTouch(agent.Get(), hero, kScriptType, "script", 1);
        highlights.Update(0.0f);

        ASSERT_NO_FATAL_FAILURE(ClickOnHeader(kSecondCard, kMenuButton));
        ASSERT_NO_FATAL_FAILURE(Click("Move up"));

        EXPECT_EQ(Files(), (Vector<String>{"scripts/b.luau", "scripts/a.luau"}));
        EXPECT_LT(Require(Find(kSecondCard)).minY, Require(Find(kFirstCard)).minY);
        EXPECT_EQ(highlights.FindMark(hero, kScriptType, "script", 1), nullptr);
        ASSERT_EQ(History().Undo(ActiveScene()), EditResult::Applied);
        EXPECT_EQ(Files(), kBothFiles);
        highlights.Reset();
    }

    TEST_F(SceneEditorScriptCardsTest, TheCheckboxOfACardSwitchesItsOwnScript) {
        ASSERT_NO_FATAL_FAILURE(ClickOnHeader(kSecondCard, kEnabledBox));

        const Vector<ScriptComponent*> scripts = Scripts();
        ASSERT_EQ(scripts.size(), 2u);
        EXPECT_TRUE(scripts[0]->IsEnabled());
        EXPECT_FALSE(scripts[1]->IsEnabled());
    }

}  // namespace BECore::Tests
