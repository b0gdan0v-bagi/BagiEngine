// Undo and redo in the Scene Editor: the widget and its two shipped bars over a scene of this process, drawn in an ImGui context with no backend.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FakeControlEndpoint.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/HotkeyDispatch.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr StringView kToolbarAsset = "SceneEditorToolbarPanel";
        constexpr StringView kInspectorAsset = "SceneInspectorPanel";
        constexpr StringView kAddress = "ws://127.0.0.1:8765";

        constexpr StringView kNodes =
            R"(<node name="Board" layer="1"><components><component type="TransformComponent" x="10" width="80" height="60"/><component type="TextComponent" text="Hi"/></components><children><node name="Cell"/></children></node><node ref="nodes/UndoPanel"/>)";
        constexpr StringView kPanelFile =
            R"(<node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel"/></elements></component></components></node>)";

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

    class SceneEditorUndoTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            History().Clear();
            _dir = TestTempDirectory("scene_editor_undo");
            MakeEmptyDirectory(_dir);
            MakeDirectory(_dir / "nodes");
            WriteFile(_dir / "nodes" / "UndoPanel.xml", kPanelFile);
            const Path panels = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
            for (const StringView asset : {kToolbarAsset, kInspectorAsset}) {
                WriteFile(_dir / Format("{}.xml", asset), ReadFile(panels / Format("{}.xml", asset)));
            }
            const String sceneText = SceneConfigText(kNodes);
            _sceneFile = _dir / "SceneConfig.xml";
            WriteFile(_sceneFile, sceneText);
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _config.Initialize();
            XmlDocument document;
            ASSERT_TRUE(document.LoadFromString(sceneText.c_str()));
            _manager = LoadSceneManager(document.GetRoot(), MakeDirectoryNodeLoader(_dir));
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            // The chords are pressed as the keys they name, on every platform
            io.ConfigMacOSXBehaviors = false;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            ASSERT_NO_FATAL_FAILURE(StartBar(_toolbar, kToolbarAsset));
            ASSERT_NO_FATAL_FAILURE(StartBar(_inspector, kInspectorAsset));
            _editor = New<SceneEditorWidget>();
            _editor->SetConfigManager(_config);
            XmlDeserializer widgetConfig;
            ASSERT_TRUE(_editor->Initialize(widgetConfig));
            Settle();
        }

        void TearDown() override {
            _editor.Reset();
            _toolbar.Reset();
            _inspector.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            History().Clear();
            RemoveDirectory(_dir);
        }

        static SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

        void StartBar(IntrusivePtr<AssetPanelWidget>& widget, StringView asset) {
            widget = New<AssetPanelWidget>();
            widget->SetConfigManager(_config);
            widget->SetAsset(asset);
            const UniquePtr<IDeserializer> deserializer = _config.CreateDeserializer(PoolString::Intern(asset));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(widget->Initialize(*deserializer));
        }

        /// A frame of the editor, in the order of WidgetsConfig: the bars update, then the Scene Editor draws
        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _toolbar->Update();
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

        void Run(PoolString command) {
            EditorCommandEvent::Emit(command);
            Settle();
        }

        [[nodiscard]] Scene& ActiveScene() {
            return Require(_manager->GetActiveScene());
        }

        [[nodiscard]] SceneNode& Node(StringView name) {
            return Require(FindNodeBelow(ActiveScene().GetRootNode(), name));
        }

        void Select(SceneNode& node) {
            SelectSceneNodeRequestEvent::Emit(&ActiveScene(), &node);
            Settle();
        }

        [[nodiscard]] bool IsDirty() const {
            return _editor->GetInspected().dirty;
        }

        /// The ids of the unsaved documents of the editor: the scene and the node files that wait for a Save
        [[nodiscard]] size_t UnsavedNodeFiles() {
            Vector<EditorDocumentState> documents;
            _editor->AppendDocuments(documents);
            return static_cast<size_t>(eastl::count_if(documents.begin(), documents.end(), [](const EditorDocumentState& document) { return document.kind == EditorDocumentKind::NodeFile; }));
        }

        Path _dir;
        Path _sceneFile;
        FileSystem _fileSystem;
        ConfigManager _config{_fileSystem};
        IntrusivePtr<SceneManager> _manager;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<AssetPanelWidget> _toolbar;
        IntrusivePtr<AssetPanelWidget> _inspector;
        IntrusivePtr<SceneEditorWidget> _editor;
    };

    TEST_F(SceneEditorUndoTest, TheCommandsTakeAStepBackAndRepeatItAndTheUnsavedMarkFollowsTheSave) {
        ASSERT_TRUE(History().RenameNode(ActiveScene(), Node("Board"), "Renamed"_intern));
        EXPECT_TRUE(IsDirty());

        Run(EditorCommandIds::kEditUndo);

        EXPECT_EQ(Node("Board").GetName(), "Board"_intern);
        EXPECT_FALSE(IsDirty());
        EXPECT_EQ(_editor->GetInspected().name, StringView("Board")) << "the node of the step is not selected";

        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(_editor->GetInspected().name, StringView("Renamed"));
        ASSERT_TRUE(IsDirty());

        const String loaded = ReadFile(_sceneFile);
        Run(EditorCommandIds::kSceneSave);
        EXPECT_NE(ReadFile(_sceneFile), loaded);
        EXPECT_FALSE(IsDirty());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_TRUE(IsDirty()) << "the file holds the name that was taken back";
        Run(EditorCommandIds::kEditRedo);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, AnUndoneRemovalSelectsTheNodeThatCameBackAndItsRedoLeavesNothingSelected) {
        Select(Node("Cell"));
        ASSERT_TRUE(History().RemoveNode(ActiveScene(), Node("Cell")));
        Settle();
        ASSERT_FALSE(_editor->GetInspected().hasSelection);

        Run(EditorCommandIds::kEditUndo);

        EXPECT_EQ(_editor->GetInspected().name, StringView("Cell"));
        EXPECT_EQ(_editor->GetInspected().selectionCount, 1u);

        Run(EditorCommandIds::kEditRedo);
        EXPECT_FALSE(_editor->GetInspected().hasSelection);
    }

    TEST_F(SceneEditorUndoTest, ARectTakenBackAfterASaveWaitsForItsNodeFileAgain) {
        UICanvasComponent& canvas = Require(Node("Hud").GetComponent<UICanvasComponent>());
        UIElement& panel = Require(canvas.GetRoot().FindByName("Panel"_intern));
        SceneEditCapture capture;
        IComponent* const edited[] = {&canvas};
        History().BeginEdit(ActiveScene(), capture, edited);
        panel.style.rect.x.value += 25.0f;
        ASSERT_TRUE(History().CommitEdit(ActiveScene(), capture, "Move the panel"));
        History().MarkSaved();
        ASSERT_EQ(UnsavedNodeFiles(), 0u);

        Run(EditorCommandIds::kEditUndo);

        EXPECT_EQ(UnsavedNodeFiles(), 1u);
        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(UnsavedNodeFiles(), 0u) << "the files hold this rect already";
    }

    TEST_F(SceneEditorUndoTest, InRemoteModeUndoLeavesTheLocalSceneAsItIs) {
        ASSERT_TRUE(History().RenameNode(ActiveScene(), Node("Board"), "Renamed"_intern));
        FakeControlEndpoint endpoint(R"(<node name="Board"/>)");
        RemoteSession session(endpoint.Factory());
        const RemoteSessionHandle handle = RemoteSessionRegistry::GetInstance().Register(session);
        ASSERT_TRUE(session.Attach(kAddress).has_value());

        Run(EditorCommandIds::kEditUndo);

        EXPECT_NE(FindNodeBelow(ActiveScene().GetRootNode(), "Renamed"), nullptr);
        EXPECT_TRUE(History().GetSteps().CanUndo());
        session.Detach();
    }

    TEST_F(SceneEditorUndoTest, TheUndoChordsRunOnlyWhileNoTextFieldHasTheKeyboardAndNoItemIsHeld) {
        const HotkeyMap hotkeys;
        const CommandRecorder recorder;
        char text[32] = "two words";
        bool focusText = false;
        ImVec2 button;
        const auto frame = [&] {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::Begin("Hotkeys");
            DispatchEditorHotkeys(hotkeys);
            if (focusText) {
                ImGui::SetKeyboardFocusHere();
                focusText = false;
            }
            ImGui::InputText("##text", text, sizeof(text));
            ImGui::Button("Held");
            button = ImVec2((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f, (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
            ImGui::End();
            ImGui::Render();
        };
        const auto frames = [&] {
            for (int i = 0; i < kSettleFrames; ++i) {
                frame();
            }
        };
        const auto press = [&](ImGuiKey key, bool shift) {
            for (const bool down : {true, false}) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, down);
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, down && shift);
                ImGui::GetIO().AddKeyEvent(key, down);
                frames();
            }
        };

        focusText = true;
        frames();
        ASSERT_TRUE(ImGui::GetIO().WantTextInput);
        press(ImGuiKey_Z, false);
        press(ImGuiKey_Z, true);
        EXPECT_TRUE(recorder.commands.empty()) << "a text field has the keyboard";

        // A press on the button takes the keyboard from the field and holds an item, as a drag does
        ImGui::GetIO().AddMousePosEvent(button.x, button.y);
        frames();
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        frames();
        ASSERT_FALSE(ImGui::GetIO().WantTextInput);
        press(ImGuiKey_Z, false);
        EXPECT_TRUE(recorder.commands.empty()) << "a drag is in progress";
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        frames();

        press(ImGuiKey_Z, false);
        press(ImGuiKey_Z, true);
        // The chord of mode.toggle is the application's to read
        press(ImGuiKey_E, true);
        EXPECT_EQ(recorder.commands, (Vector<PoolString>{EditorCommandIds::kEditUndo, EditorCommandIds::kEditRedo}));
    }

}  // namespace BECore::Tests
